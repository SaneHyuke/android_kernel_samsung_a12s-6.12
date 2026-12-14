// SPDX-License-Identifier: GPL-2.0
/*
 * Exynos 850 / S5E3830 (Galaxy A12s) NonGKI 6.12 bringup:
 * minimal iovmm API shim over the standard IOMMU/DMA-IOMMU API.
 *
 * The downstream 4.19 exynos-iovmm driver is tightly coupled to the
 * downstream exynos-iommu driver (dev_archdata.iommu, custom owner,
 * multi-region address spaces). Instead of porting both wholesale, this
 * shim implements the small subset used by the display and camera stacks
 * on top of the mainline exynos-iommu driver that is already present in
 * 6.12.
 */

#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/dma-mapping.h>
#include <linux/errno.h>
#include <linux/exynos_iovmm.h>
#include <linux/iommu.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/slab.h>

struct iovmm_mapping {
	struct list_head node;
	struct device *dev;
	dma_addr_t iova;
	size_t size;
	struct scatterlist *sg;
	int nents;
	enum dma_data_direction direction;
	phys_addr_t phys;	/* for map_oto */
	bool oto;
};

static LIST_HEAD(iovmm_mappings);
static DEFINE_MUTEX(iovmm_lock);

static struct iovmm_mapping *iovmm_find(struct device *dev, dma_addr_t iova)
{
	struct iovmm_mapping *m;

	list_for_each_entry(m, &iovmm_mappings, node) {
		if (m->dev == dev && m->iova == iova)
			return m;
	}
	return NULL;
}

static void iovmm_record(struct device *dev, dma_addr_t iova, size_t size,
			 struct scatterlist *sg, int nents,
			 enum dma_data_direction direction, phys_addr_t phys,
			 bool oto)
{
	struct iovmm_mapping *m;

	m = kzalloc(sizeof(*m), GFP_KERNEL);
	if (!m)
		return;

	m->dev = dev;
	m->iova = iova;
	m->size = size;
	m->sg = sg;
	m->nents = nents;
	m->direction = direction;
	m->phys = phys;
	m->oto = oto;

	mutex_lock(&iovmm_lock);
	list_add_tail(&m->node, &iovmm_mappings);
	mutex_unlock(&iovmm_lock);
}

int iovmm_activate(struct device *dev)
{
	/* DMA-IOMMU instantiates the default domain on demand. */
	return 0;
}

void iovmm_deactivate(struct device *dev)
{
}

struct iommu_domain *get_domain_from_dev(struct device *dev)
{
	return iommu_get_domain_for_dev(dev);
}

dma_addr_t iovmm_map(struct device *dev, struct scatterlist *sg, off_t offset,
		size_t size, enum dma_data_direction direction, int prot)
{
	int nents, mapped;
	dma_addr_t iova;

	if (!dev || !sg || !size)
		return DMA_MAPPING_ERROR;

	nents = sg_nents_for_len(sg, offset + size);
	if (nents <= 0)
		return DMA_MAPPING_ERROR;

	/* Skip @offset bytes inside the sg list. */
	while (sg && offset >= sg->length) {
		offset -= sg->length;
		sg = sg_next(sg);
		nents--;
	}
	if (!sg)
		return DMA_MAPPING_ERROR;

	mapped = dma_map_sg(dev, sg, nents, direction);
	if (!mapped)
		return DMA_MAPPING_ERROR;

	iova = sg_dma_address(sg) + offset;
	iovmm_record(dev, iova, size, sg, nents, direction, 0, false);

	return iova;
}

void iovmm_unmap(struct device *dev, dma_addr_t iova)
{
	struct iovmm_mapping *m;

	mutex_lock(&iovmm_lock);
	m = iovmm_find(dev, iova);
	if (m)
		list_del(&m->node);
	mutex_unlock(&iovmm_lock);

	if (!m) {
		dev_err(dev, "%s: no mapping for iova 0x%llx\n", __func__,
			(unsigned long long)iova);
		return;
	}

	dma_unmap_sg(dev, m->sg, m->nents, m->direction);
	kfree(m);
}

int iovmm_map_oto(struct device *dev, phys_addr_t phys, size_t size)
{
	struct iommu_domain *domain;
	unsigned long iova = phys;
	int ret;

	domain = iommu_get_domain_for_dev(dev);
	if (!domain)
		return -ENODEV;

	ret = iommu_map(domain, iova, phys, PAGE_ALIGN(size),
			IOMMU_READ | IOMMU_WRITE, GFP_KERNEL);
	if (ret)
		return ret;

	iovmm_record(dev, iova, PAGE_ALIGN(size), NULL, 0, DMA_BIDIRECTIONAL,
		     phys, true);

	return 0;
}

void iovmm_unmap_oto(struct device *dev, phys_addr_t phys)
{
	struct iommu_domain *domain;
	struct iovmm_mapping *m;

	domain = iommu_get_domain_for_dev(dev);
	if (!domain)
		return;

	iommu_unmap(domain, (unsigned long)phys, PAGE_SIZE);

	mutex_lock(&iovmm_lock);
	m = iovmm_find(dev, (dma_addr_t)phys);
	if (m)
		list_del(&m->node);
	mutex_unlock(&iovmm_lock);

	kfree(m);
}

void iovmm_set_fault_handler(struct device *dev,
			     iommu_fault_handler_t handler, void *token)
{
	struct iommu_domain *domain = iommu_get_domain_for_dev(dev);

	if (!domain)
		return;

	iommu_set_fault_handler(domain, handler, token);
}

dma_addr_t exynos_iovmm_map_userptr(struct device *dev, unsigned long vaddr,
				    size_t size, int prot)
{
	/* Userptr (SVA-style) mapping is not supported by the 6.1 shim yet. */
	return DMA_MAPPING_ERROR;
}

void exynos_iovmm_unmap_userptr(struct device *dev, dma_addr_t iova)
{
}

/*
 * Debug helper used by the camera/GDC/scaler watchdog paths. The downstream
 * SysMMU implementation walked the private page table; with DMA-IOMMU the
 * equivalent diagnostic is the attached domain. Report the real domain state
 * instead of pretending we have a downstream SysMMU register dump.
 */
void exynos_sysmmu_show_status(struct device *dev)
{
	struct iommu_domain *domain;

	if (!dev)
		return;

	domain = iommu_get_domain_for_dev(dev);
	if (!domain) {
		dev_warn(dev, "iovmm: no IOMMU domain attached\n");
		return;
	}

	dev_info(dev, "iovmm: IOMMU domain attached (type=%d)\n", domain->type);
}
EXPORT_SYMBOL_GPL(exynos_sysmmu_show_status);
