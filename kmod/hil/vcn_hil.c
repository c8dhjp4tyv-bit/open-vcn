// SPDX-License-Identifier: GPL-2.0-only
/*
 * Test helper: park the VCN VCPU in an idle loop and give one process
 * access to the VCN registers and a VRAM buffer, so a firmware image can
 * run in the emulator against the real engine.  Closing the device powers
 * VCN down and restores the driver's firmware.  Nothing is written to disk.
 */
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/miscdevice.h>
#include <linux/kprobes.h>
#include <linux/delay.h>
#include <linux/vmalloc.h>
#include <linux/firmware.h>
#include "amdgpu.h"
#include "fw_blob.h"		/* idle firmware */
#include "vcn_hil.h"

static struct pci_dev *pdev;
static struct amdgpu_device *adev;
static struct amdgpu_vcn_inst *vi;
static struct amdgpu_bo *bo;
static u64 bo_gpu;
static void *bo_cpu;
static bool active;
static bool proxy_dead;
static u8 *user_fw;
static atomic_t users = ATOMIC_INIT(0);
static typeof(&amdgpu_bo_create_kernel) p_create;
static typeof(&amdgpu_bo_free_kernel) p_free;

static void *find_sym(const char *name)
{
	struct kprobe kp = { .symbol_name = name };
	unsigned long a;

	if (register_kprobe(&kp))
		return NULL;
	a = (unsigned long)kp.addr;
	unregister_kprobe(&kp);
	/* kprobes skip the ENDBR at the function start */
	if (*(u32 *)(a - 4) == 0xfa1e0ff3)
		a -= 4;
	return (void *)a;
}

static void window0_vmid_clear(void)
{
	u32 reg = adev->reg_offset[UVD_HWIP][0][1] + 0x01fc;

	writel(0, (void __iomem *)adev->rmmio + reg * 4);
	readl((void __iomem *)adev->rmmio + reg * 4);
}

static void copy_fw(const u8 *file)
{
	const struct common_firmware_header *h = (const void *)file;
	u32 size = le32_to_cpu(h->ucode_size_bytes);

	memcpy_toio(vi->cpu_addr, file + le32_to_cpu(h->ucode_array_offset_bytes), size);
	memset_io(vi->cpu_addr + size, 0, vi->fw_shared.cpu_addr - vi->cpu_addr - size);
	mb();
}

static int begin(bool native)
{
	unsigned int busy;
	int i, tries;

	for (tries = 0; tries < 50; tries++) {
		mutex_lock(&vi->vcn_pg_lock);
		busy = atomic_read(&vi->total_submission_cnt);
		busy += atomic_read(&vi->ring_dec.fence_drv.last_seq) != vi->ring_dec.fence_drv.sync_seq;
		for (i = 0; i < vi->num_enc_rings; i++)
			busy += atomic_read(&vi->ring_enc[i].fence_drv.last_seq) !=
				vi->ring_enc[i].fence_drv.sync_seq;
		if (!busy && vi->cur_state == AMD_PG_STATE_GATE)
			break;
		mutex_unlock(&vi->vcn_pg_lock);
		msleep(100);
	}
	if (tries == 50)
		return -EBUSY;
	proxy_dead = false;
	window0_vmid_clear();
	copy_fw(!native ? vcn_test_fw : user_fw ? user_fw : vi->fw->data);
	memset_io(bo_cpu, 0, VCN_HIL_BO_SIZE);
	vi->set_pg_state(vi, AMD_PG_STATE_UNGATE);
	active = true;
	writel(0, (void __iomem *)adev->rmmio + (0x7e00 + 0x5d6) * 4);
	dev_info(&pdev->dev, "vcn_hil: begin, state %d, bo %llx\n", vi->cur_state, bo_gpu);
	dev_info(&pdev->dev, "vcn_hil: kernel view STATUS %x LMI %x, base %llx size %llx\n",
		 readl((void __iomem *)adev->rmmio + (0x7e00 + 0x26f) * 4),
		 readl((void __iomem *)adev->rmmio + (0x7e00 + 0x227) * 4),
		 (u64)adev->rmmio_base, (u64)adev->rmmio_size);
	return vi->cur_state == AMD_PG_STATE_UNGATE ? 0 : -EIO;
}

static void __iomem *uvd(u32 r)
{
	return (void __iomem *)adev->rmmio + (adev->reg_offset[UVD_HWIP][0][1] + r) * 4;
}

/* The driver resets an engine that hangs, and the whole console freezes when
 * that cuts memory requests in half.  Hold the memory port first. */
static void hold_memory(void)
{
	int i;

	/* UVD_STATUS: idle, LMI_STATUS: nothing under way, and no encoder unit
	 * busy.  Our firmware always reports idle, so the others matter. */
	for (i = 0; i < 20; i++) {
		if ((readl(uvd(0x26f)) & 7) == 2 && (readl(uvd(0x227)) & 0xf) == 0xf &&
		    !(readl(uvd(0x5c3)) & 0x1fff003f))
			return;
		msleep(1);
	}
	writel(readl(uvd(0x1fd)) | 0x100, uvd(0x1fd));	/* LMI_CTRL2: stall the arbiter */
	for (i = 0; i < 100 && (readl(uvd(0x227)) & 0x240) != 0x240; i++)
		msleep(1);
	dev_warn(&pdev->dev, "vcn_hil: engine hangs, memory port held after %d ms, LMI %x, encoder %x\n",
		 i, readl(uvd(0x227)), readl(uvd(0x5c3)));
	/* The driver resets only the processor and the memory interface.  A unit
	 * that still hangs would freeze the console at the next start. */
	writel(readl(uvd(0x260)) | 0x39b10, uvd(0x260));
	readl(uvd(0x260));
	msleep(1);
	writel(readl(uvd(0x260)) & 0xffff & ~0x39b10, uvd(0x260));
	readl(uvd(0x260));
}

static void end(void)
{
	if (!active)
		return;
	hold_memory();
	vi->set_pg_state(vi, AMD_PG_STATE_GATE);
	window0_vmid_clear();
	copy_fw(vi->fw->data);
	active = false;
	dev_info(&pdev->dev, "vcn_hil: end, state %d, driver firmware restored\n", vi->cur_state);
	mutex_unlock(&vi->vcn_pg_lock);
}

/* Registers the host aperture does not reach: ask the parked VCPU. */
static bool vcpu_only(u32 r)
{
	return (r >= 0x80 && r < 0x100) || r >= 0x800;
}

static int proxy(u32 addr, u32 *v, int op)
{
	int i;

	if (proxy_dead)
		return -EIO;
	wmb();
	writel(addr, uvd(0x5d7));
	writel(*v, uvd(0x5d8));
	writel(op, uvd(0x5d6));
	for (i = 0; i < 20000; i++) {
		if (readl(uvd(0x5d6)) == 0) {
			if (op != 2)
				*v = readl(uvd(0x5d8));
			return 0;
		}
	}
	proxy_dead = true;
	dev_err(&pdev->dev, "vcn_hil: VCPU did not answer: op %d addr %x\n", op, addr);
	return -ETIMEDOUT;
}

static long hil_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct vcn_hil_info info = { .gpu_addr = bo_gpu, .bo_size = VCN_HIL_BO_SIZE,
				     .reg_base = adev->reg_offset[UVD_HWIP][0][1] };
	int r;

	if (cmd == VCN_HIL_RD || cmd == VCN_HIL_WR || cmd == VCN_HIL_PORT ||
	    cmd == VCN_HIL_SELECT || cmd == VCN_HIL_ENC) {
		struct vcn_hil_reg rg;
		void __iomem *a;

		if (!active)
			return -EINVAL;
		if (copy_from_user(&rg, (void __user *)arg, sizeof(rg)))
			return -EFAULT;
		if (cmd == VCN_HIL_PORT || cmd == VCN_HIL_SELECT) {
			r = proxy(rg.r, &rg.v, cmd == VCN_HIL_PORT ? 3 : 4);
			if (r)
				return r;
			return copy_to_user((void __user *)arg, &rg, sizeof(rg)) ? -EFAULT : 0;
		}
		if (cmd == VCN_HIL_ENC) {
			if (rg.r > 2)
				return -ERANGE;
			r = proxy(rg.v, &rg.v, 5 + rg.r);
			if (r)
				return r;
			return copy_to_user((void __user *)arg, &rg, sizeof(rg)) ? -EFAULT : 0;
		}
		if (rg.r >= VCN_HIL_MAX_R)
			return -ERANGE;
		a = (void __iomem *)adev->rmmio + (info.reg_base + rg.r) * 4;
		if (vcpu_only(rg.r)) {
			r = proxy(0x9feffe00u + rg.r * 4, &rg.v, cmd == VCN_HIL_WR ? 2 : 1);
			if (r || cmd == VCN_HIL_WR)
				return r;
			return copy_to_user((void __user *)arg, &rg, sizeof(rg)) ? -EFAULT : 0;
		}
		if (cmd == VCN_HIL_WR) {
			wmb();
			writel(rg.v, a);
			return 0;
		}
		rg.v = readl(a);
		return copy_to_user((void __user *)arg, &rg, sizeof(rg)) ? -EFAULT : 0;
	}
	if (cmd == VCN_HIL_LOAD) {
		struct vcn_hil_fw uf;
		const struct common_firmware_header *h;
		u8 *b;

		if (active || copy_from_user(&uf, (void __user *)arg, sizeof(uf)))
			return -EINVAL;
		if (uf.len < sizeof(*h) || uf.len > vi->fw->size)
			return -EINVAL;
		b = vmalloc(uf.len);
		if (!b)
			return -ENOMEM;
		h = (const void *)b;
		if (copy_from_user(b, (void __user *)(uintptr_t)uf.ptr, uf.len) ||
		    le32_to_cpu(h->ucode_array_offset_bytes) > uf.len ||
		    le32_to_cpu(h->ucode_size_bytes) > uf.len - le32_to_cpu(h->ucode_array_offset_bytes)) {
			vfree(b);
			return -EINVAL;
		}
		vfree(user_fw);
		user_fw = b;
		return 0;
	}
	if (cmd != VCN_HIL_BEGIN && cmd != VCN_HIL_BEGIN_NATIVE)
		return -ENOTTY;
	if (active)
		return -EBUSY;
	r = begin(cmd == VCN_HIL_BEGIN_NATIVE);
	if (r)
		return r;
	return copy_to_user((void __user *)arg, &info, sizeof(info)) ? -EFAULT : 0;
}

static int hil_mmap(struct file *f, struct vm_area_struct *vma)
{
	u64 off = (u64)vma->vm_pgoff << PAGE_SHIFT;
	unsigned long len = vma->vm_end - vma->vm_start;

	if (off == VCN_HIL_MMAP_BO && len <= VCN_HIL_BO_SIZE) {
		vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
		return io_remap_pfn_range(vma, vma->vm_start,
			(adev->gmc.aper_base + bo_gpu - adev->gmc.vram_start) >> PAGE_SHIFT,
			len, vma->vm_page_prot);
	}
	return -EINVAL;
}

static int hil_open(struct inode *i, struct file *f)
{
	return atomic_cmpxchg(&users, 0, 1) ? -EBUSY : 0;
}

static int hil_release(struct inode *i, struct file *f)
{
	end();
	vfree(user_fw);
	user_fw = NULL;
	atomic_set(&users, 0);
	return 0;
}

static const struct file_operations fops = {
	.owner = THIS_MODULE, .open = hil_open, .release = hil_release,
	.unlocked_ioctl = hil_ioctl, .mmap = hil_mmap,
};
static struct miscdevice misc = { .minor = MISC_DYNAMIC_MINOR, .name = "vcn_hil",
				  .fops = &fops, .mode = 0600 };

static int __init hil_init(void)
{
	const struct common_firmware_header *h = (const void *)vcn_test_fw;
	int r = -EINVAL;

	while ((pdev = pci_get_device(PCI_VENDOR_ID_ATI, PCI_ANY_ID, pdev)))
		if (pdev->driver && !strcmp(pdev->driver->name, "amdgpu"))
			break;
	if (!pdev)
		return -ENODEV;
	if (!pci_get_drvdata(pdev)) {
		pci_dev_put(pdev);
		return -ENODEV;
	}
	adev = drm_to_adev(pci_get_drvdata(pdev));
	vi = &adev->vcn.inst[0];
	if (adev->pdev != pdev || vi->adev != adev || !vi->fw || !vi->cpu_addr ||
	    !vi->set_pg_state || adev->vcn.num_vcn_inst != 1 || vi->num_enc_rings != 2 ||
	    amdgpu_ip_version(adev, UVD_HWIP, 0) != IP_VERSION(2, 0, 3) ||
	    adev->firmware.load_type == AMDGPU_FW_LOAD_PSP || !adev->reg_offset[UVD_HWIP][0][1] ||
	    le32_to_cpu(h->ucode_size_bytes) + le32_to_cpu(h->ucode_array_offset_bytes) > vcn_test_fw_len)
		goto put;
	p_create = find_sym("amdgpu_bo_create_kernel");
	p_free = find_sym("amdgpu_bo_free_kernel");
	r = -ENOENT;
	if (!p_create || !p_free)
		goto put;
	r = p_create(adev, VCN_HIL_BO_SIZE, 0x10000, AMDGPU_GEM_DOMAIN_VRAM, &bo, &bo_gpu, &bo_cpu);
	if (r)
		goto put;
	r = -ERANGE;
	if (bo_gpu < adev->gmc.vram_start ||
	    bo_gpu + VCN_HIL_BO_SIZE > adev->gmc.vram_start + adev->gmc.visible_vram_size)
		goto free;
	r = misc_register(&misc);
	if (r)
		goto free;
	dev_info(&pdev->dev, "vcn_hil: ready, bo %llx aper %llx vram %llx regs %x\n", bo_gpu,
		 (u64)adev->gmc.aper_base, adev->gmc.vram_start, adev->reg_offset[UVD_HWIP][0][1]);
	return 0;
free:
	p_free(&bo, &bo_gpu, &bo_cpu);
put:
	pci_dev_put(pdev);
	return r;
}

static void __exit hil_exit(void)
{
	misc_deregister(&misc);
	p_free(&bo, &bo_gpu, &bo_cpu);
	pci_dev_put(pdev);
}

module_init(hil_init);
module_exit(hil_exit);
MODULE_DESCRIPTION("VCN hardware-in-the-loop test helper");
MODULE_LICENSE("GPL");
