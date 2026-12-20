/*
 * Emulated USB mass storage device (Bulk-Only Transport + SCSI) backed by a
 * disk image file. Used only by the host test harness.
 */
#ifndef MOCK_USB_H
#define MOCK_USB_H

#include <stdint.h>
#include "usb_bot.h"

/* fault injection bits */
#define MF_UNIT_ATTENTION	0x001	/* first command reports power-on reset */
#define MF_NOT_READY		0x002	/* first TURs report "becoming ready" */
#define MF_CBW_TIMEOUT		0x004	/* random CBW timeouts (host must reset) */
#define MF_READ_STALL		0x008	/* random stalls in READ data phase */
#define MF_WRITE_UA		0x010	/* random UNIT ATTENTION on WRITE */
#define MF_MAXLUN_STALL		0x020	/* GET MAX LUN stalls */
#define MF_DESC_SENSE		0x040	/* descriptor format sense data */
#define MF_NO_SYNC		0x080	/* SYNCHRONIZE CACHE not supported */
#define MF_CSW_STALL		0x100	/* random stall when reading the CSW */
#define MF_SHORT_BULK		0x200	/* cap each bulk transfer at 16 KiB */
#define MF_ODD_CSW_SIG		0x400	/* non-standard CSW signature (some bridges) */
#define MF_UAS			0x800	/* USB Attached SCSI with bulk streams */
#define MF_UAS_HS		0x1000	/* UAS without streams (high speed) */
#define MF_UAS_DROP		0x2000	/* UAS: random commands never answered */

void *mock_usb_open(const char *image, uint32_t block_size, int faults,
		const usb_ops **ops);
void mock_usb_close(void *ctx);
/* counters for assertions */
void mock_usb_counters(void *ctx, uint64_t *cmds, uint64_t *rw16,
		uint64_t *resets, uint64_t *faults_injected);
/* power-cycle style failure: drop the device (ENODEV from now on) */
void mock_usb_unplug(void *ctx);

#endif
