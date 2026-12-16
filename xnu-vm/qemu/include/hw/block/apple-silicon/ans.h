#ifndef HW_BLOCK_APPLE_SILICON_ANS_H
#define HW_BLOCK_APPLE_SILICON_ANS_H

#include "hw/arm/apple-silicon/dt.h"
#include "hw/misc/apple-silicon/a7iop/base.h"
#include "hw/pci/pci.h"
#include "hw/core/sysbus.h"

SysBusDevice *apple_ans_from_node(AppleDTNode *node, AppleA7IOPVersion version,
                                  PCIBus *pci_bus);

/* Attach the storage on Mac boards where the NVMe PCI function is internal. */
void apple_ans_attach_internal_drive(SysBusDevice* dev,
                                     BlockBackend* drive,
                                     MemoryRegion* ram,
                                     hwaddr        dram);

/* Start the ANS I/O processor once the cold reset has completed. */
void apple_ans_power_on(SysBusDevice* dev);

#endif /* HW_BLOCK_APPLE_SILICON_ANS_H */
