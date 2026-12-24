// SPDX-License-Identifier: GPL-2.0-only
/*
 * Test helper: replace the VCN firmware copy in the amdgpu buffer while
 * VCN is powered down, and put the original back on unload.  Nothing is
 * written to disk; a reboot always returns to the original firmware.
 */
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include "amdgpu.h"
#include "fw_blob.h"		/* vcn_test_fw[], vcn_test_fw_len: container file */

static bool dry_run = true;
module_param(dry_run, bool, 0444);
MODULE_PARM_DESC(dry_run, "only check the state, change nothing (default)");

static bool recover;
module_param(recover, bool, 0444);
MODULE_PARM_DESC(recover, "finish stuck VCN fences and load the driver's own firmware again");

static struct pci_dev *pdev;
static struct amdgpu_vcn_inst *vi;
static size_t bo_size;
static bool swapped;

/* Take the VCN power lock with VCN off and no job pending. */
static int lock_idle(void)
{
	int i, tries;

	for (tries = 0; tries < 50; tries++) {
		unsigned int busy = atomic_read(&vi->total_submission_cnt);

		mutex_lock(&vi->vcn_pg_lock);
		for (i = 0; i < vi->num_enc_rings; i++)
			busy += atomic_read(&vi->ring_enc[i].fence_drv.last_seq) !=
				vi->ring_enc[i].fence_drv.sync_seq;
		busy += atomic_read(&vi->ring_dec.fence_drv.last_seq) !=
			vi->ring_dec.fence_drv.sync_seq;
		if (!busy && vi->cur_state == AMD_PG_STATE_GATE)
			return 0;
		mutex_unlock(&vi->vcn_pg_lock);
		msleep(100);
	}
	return -EBUSY;
}

/*
 * After a failed test the rings hold fences that never signal.  Write the
 * expected values as the engine would; the driver's fallback timer then
 * completes them and its idle work powers VCN down.
 */
static void finish_fences(void)
{
	struct amdgpu_ring *rings[] = { &vi->ring_dec, &vi->ring_enc[0], &vi->ring_enc[1] };
	int i;

	for (i = 0; i < ARRAY_SIZE(rings); i++) {
		struct amdgpu_fence_driver *drv = &rings[i]->fence_drv;

		if (atomic_read(&drv->last_seq) != drv->sync_seq && drv->cpu_addr) {
			dev_info(&pdev->dev, "vcn_swap: finishing %s fence %x -> %x\n",
				 rings[i]->name, atomic_read(&drv->last_seq), drv->sync_seq);
			*drv->cpu_addr = cpu_to_le32(drv->sync_seq);
			mb();
			mod_timer(&drv->fallback_timer, jiffies + 1);
		}
	}
	msleep(100);
}

static void rings_ready(void)
{
	vi->ring_dec.sched.ready = true;
	vi->ring_enc[0].sched.ready = true;
	vi->ring_enc[1].sched.ready = true;
}

/*
 * UVD_LMI_VCPU_CACHE_VMID (window 0, the firmware itself) survives a VCPU
 * reset, and neither the driver nor the original firmware sets it.  An
 * early test build left it non-zero.  Its normal value is 0.
 */
static int clear_window0_vmid(void)
{
	struct amdgpu_device *adev = vi->adev;
	u32 reg = adev->reg_offset[UVD_HWIP][0][1] + 0x01fc, old, now;

	if (!adev->reg_offset[UVD_HWIP][0][1] || reg * 4 >= adev->rmmio_size)
		return -EINVAL;
	old = readl((void __iomem *)adev->rmmio + reg * 4);
	writel(0, (void __iomem *)adev->rmmio + reg * 4);
	now = readl((void __iomem *)adev->rmmio + reg * 4);
	dev_info(&pdev->dev, "vcn_swap: window 0 VMID (reg %x) %08x -> %08x\n", reg, old, now);
	return now ? -EIO : 0;
}

/* A test build of the firmware can leave notes at the start of its context
 * memory (cache window 2). */
static void dump_log(void)
{
	size_t off = AMDGPU_GPU_PAGE_ALIGN(vi->fw->size + 4) + AMDGPU_VCN_STACK_SIZE;
	u32 log[64];

	memcpy_fromio(log, vi->cpu_addr + off, sizeof(log));
	if (log[0])
		print_hex_dump(KERN_INFO, "vcn_swap log ", DUMP_PREFIX_OFFSET, 32, 4, log, sizeof(log), false);
}

/* Same steps as amdgpu_vcn_resume(): driver firmware, rest cleared. */
static int load_driver_fw(void)
{
	const struct common_firmware_header *hdr = (const void *)vi->fw->data;
	u32 size = le32_to_cpu(hdr->ucode_size_bytes);
	int r;

	r = lock_idle();
	if (r) {				/* a job hangs */
		finish_fences();
		r = lock_idle();
	}
	if (r)
		return r;
	dump_log();
	memcpy_toio(vi->cpu_addr, vi->fw->data + le32_to_cpu(hdr->ucode_array_offset_bytes), size);
	memset_io(vi->cpu_addr + size, 0, vi->fw_shared.cpu_addr - vi->cpu_addr - size);
	mb();
	r = clear_window0_vmid();
	if (!r)
		rings_ready();
	mutex_unlock(&vi->vcn_pg_lock);
	dev_info(&pdev->dev, "vcn_swap: driver firmware restored (%d)\n", r);
	return r;
}

static int __init vcn_swap_init(void)
{
	const struct common_firmware_header *old, *new = (const void *)vcn_test_fw;
	struct amdgpu_device *adev;
	struct drm_device *ddev;
	u32 old_size, new_size, new_off;
	int r;

	while ((pdev = pci_get_device(PCI_VENDOR_ID_ATI, PCI_ANY_ID, pdev)))
		if (pdev->driver && !strcmp(pdev->driver->name, "amdgpu"))
			break;
	if (!pdev)
		return -ENODEV;
	r = -EINVAL;
	ddev = pci_get_drvdata(pdev);
	if (!ddev)
		goto put;
	adev = drm_to_adev(ddev);
	vi = &adev->vcn.inst[0];
	/* The struct layout must match the running kernel. */
	if (adev->pdev != pdev || vi->adev != adev || adev->vcn.num_vcn_inst != 1 ||
	    vi->num_enc_rings != 2 || !vi->cpu_addr || !vi->vcpu_bo || !vi->fw ||
	    amdgpu_ip_version(adev, UVD_HWIP, 0) != IP_VERSION(2, 0, 3) ||
	    adev->firmware.load_type == AMDGPU_FW_LOAD_PSP ||
	    (adev->pg_flags & AMD_PG_SUPPORT_VCN_DPG)) {
		dev_err(&pdev->dev, "vcn_swap: unexpected driver state: pdev %d adev %d inst %d enc %d cpu %d bo %d fw %d ip %08x load %d pg %08x\n",
			adev->pdev == pdev, vi->adev == adev, adev->vcn.num_vcn_inst, vi->num_enc_rings,
			!!vi->cpu_addr, !!vi->vcpu_bo, !!vi->fw, amdgpu_ip_version(adev, UVD_HWIP, 0),
			adev->firmware.load_type, adev->pg_flags);
		goto put;
	}
	old = (const void *)vi->fw->data;
	old_size = le32_to_cpu(old->ucode_size_bytes);
	new_size = le32_to_cpu(new->ucode_size_bytes);
	new_off = le32_to_cpu(new->ucode_array_offset_bytes);
	bo_size = amdgpu_bo_size(vi->vcpu_bo);
	if (new_size > old_size || old_size > bo_size ||
	    new_off > vcn_test_fw_len || new_size > vcn_test_fw_len - new_off)
		goto put;
	dev_info(&pdev->dev, "vcn_swap: old %u new %u bo %zu state %d\n",
		 old_size, new_size, bo_size, vi->cur_state);
	if (dry_run)
		return 0;
	if (recover) {
		r = load_driver_fw();
		if (r)
			goto put;
		return 0;
	}
	r = lock_idle();
	if (r) {
		dev_err(&pdev->dev, "vcn_swap: VCN is busy\n");
		goto put;
	}
	/* fw_shared at the end of the buffer belongs to the driver: keep it. */
	memset_io(vi->cpu_addr, 0, vi->fw_shared.cpu_addr - vi->cpu_addr);
	memcpy_toio(vi->cpu_addr, vcn_test_fw + new_off, new_size);
	mb();
	swapped = true;
	mutex_unlock(&vi->vcn_pg_lock);
	dev_info(&pdev->dev, "vcn_swap: test firmware installed\n");
	return 0;
put:
	pci_dev_put(pdev);
	return r;
}

static void __exit vcn_swap_exit(void)
{
	if (swapped && load_driver_fw())
		dev_err(&pdev->dev, "vcn_swap: VCN still busy, original NOT restored; reboot\n");
	pci_dev_put(pdev);
}

module_init(vcn_swap_init);
module_exit(vcn_swap_exit);
MODULE_DESCRIPTION("VCN firmware test helper");
MODULE_LICENSE("GPL");
