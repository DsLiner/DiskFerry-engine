/*
 * USB Mass Storage Bulk-Only Transport (BOT) + SCSI block commands.
 *
 * The transport is written against a small ops table so that the same code
 * runs on Android (usbfs ioctls on the fd from UsbDeviceConnection) and in
 * the host test harness (an emulated device backed by a disk image).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef USB_BOT_H
#define USB_BOT_H

#include <stdint.h>
#include <stddef.h>

/* An asynchronous bulk transfer (used by UAS). */
typedef struct usb_urb {
	unsigned ep;
	unsigned stream;	/* USB 3 bulk stream ID, 0 = none */
	void *buf;
	unsigned len;
	/* set when the transfer has been reaped */
	int done;
	int status;		/* 0 or -errno (-ENOENT/-ECONNRESET: discarded) */
	unsigned actual;
	void *backend;		/* owned by the ops implementation */
} usb_urb;

typedef struct usb_ops {
	/* Each returns bytes transferred (>= 0) or -errno.
	 * -EPIPE means the endpoint stalled, -ENODEV that the device is gone. */
	int (*bulk)(void *ctx, unsigned ep, void *buf, unsigned len,
			unsigned timeout_ms);
	int (*control)(void *ctx, uint8_t req_type, uint8_t req,
			uint16_t value, uint16_t index, void *data,
			uint16_t len, unsigned timeout_ms);
	int (*clear_halt)(void *ctx, unsigned ep);

	/* --- asynchronous transfers, needed for UAS only --- */
	int (*submit)(void *ctx, usb_urb *u);
	/* Waits up to timeout_ms for any submitted transfer to finish and
	 * returns it (done = 1), or NULL with *err (-ETIMEDOUT, -ENODEV). */
	usb_urb *(*reap)(void *ctx, unsigned timeout_ms, int *err);
	/* Cancels a submitted transfer; it must still be reaped. */
	int (*discard)(void *ctx, usb_urb *u);
	/* Returns the number of stream IDs (1..n) allocated, or -errno. */
	int (*alloc_streams)(void *ctx, const unsigned *eps, unsigned n_eps,
			unsigned n_streams);
	int (*free_streams)(void *ctx, const unsigned *eps, unsigned n_eps);
} usb_ops;

typedef struct bot_dev {
	const usb_ops *ops;
	void *ctx;
	unsigned ep_in, ep_out, iface;
	uint32_t tag;
	unsigned max_bulk;	/* bytes per single bulk call */
	int gone;		/* device disconnected */
	/* sense data of the last CHECK CONDITION */
	uint8_t sense_key, asc, ascq;
	unsigned resets;	/* number of reset recoveries performed */
	uint32_t csw_sig;	/* odd CSW signature learnt from this device */
	unsigned reset_delay_ms;	/* pause after a mass storage reset */
	unsigned timeout_cap_ms;	/* tests: shorten UAS timeouts */

	/* USB Attached SCSI instead of Bulk-Only (see usb_uas.c) */
	int uas;
	int uas_streams;	/* SuperSpeed: one stream per tag */
	unsigned ep_cmd, ep_status;	/* ep_in / ep_out are the data pipes */
	unsigned uas_ntags;	/* tags 1..n */
	unsigned uas_tag;
	int sense_cached;	/* sense fields came with the status IU */
	int tmf_broken;		/* task management did not work: don't retry */
	void *uas_priv;
} bot_dev;

enum { BOT_DIR_NONE = 0, BOT_DIR_IN = 1, BOT_DIR_OUT = 2 };

/* SCSI sense keys */
#define SK_NO_SENSE		0x0
#define SK_RECOVERED_ERROR	0x1
#define SK_NOT_READY		0x2
#define SK_MEDIUM_ERROR		0x3
#define SK_HARDWARE_ERROR	0x4
#define SK_ILLEGAL_REQUEST	0x5
#define SK_UNIT_ATTENTION	0x6
#define SK_DATA_PROTECT		0x7
#define SK_ABORTED_COMMAND	0xB

void bot_init(bot_dev *d, const usb_ops *ops, void *ctx,
		unsigned ep_in, unsigned ep_out, unsigned iface);
/* While set, every new command fails with -ECANCELED (connect cancelled). */
void bot_set_abort(int on);
/* Trace the next n raw usbfs transfers (diagnostics while probing). */
void bot_set_verbose(int n);
int bot_verbose_left(void);
int bot_aborted(void);

/*
 * Switches the device to USB Attached SCSI. The interface must already be
 * set to its UAS alternate setting. streams: SuperSpeed (bulk streams).
 */
int uas_attach(bot_dev *d, unsigned ep_cmd, unsigned ep_status,
		unsigned ep_data_in, unsigned ep_data_out, int streams);
void uas_detach(bot_dev *d);
int uas_command(bot_dev *d, uint8_t lun, const uint8_t *cdb,
		uint8_t cdb_len, int dir, void *buf, uint32_t len,
		uint32_t *actual, unsigned timeout_ms);
int uas_recover(bot_dev *d);
int bot_get_max_lun(bot_dev *d);
int bot_reset_recovery(bot_dev *d);

/*
 * One BOT transaction: CBW, optional data phase, CSW.
 * Returns 0 (good status), 1 (CHECK CONDITION: call REQUEST SENSE),
 * or -errno for transport failures (reset recovery already done).
 */
int bot_command(bot_dev *d, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
		int dir, void *buf, uint32_t len, uint32_t *actual,
		unsigned timeout_ms);

typedef struct scsi_inquiry_data {
	uint8_t pdt;		/* peripheral device type */
	int removable;
	char vendor[9];
	char product[17];
	char revision[5];
} scsi_inquiry_data;

/* All return 0 on success or -errno. -EROFS for write protected media. */
int scsi_inquiry(bot_dev *d, uint8_t lun, scsi_inquiry_data *out);
int scsi_wait_ready(bot_dev *d, uint8_t lun, unsigned max_ms);
int scsi_request_sense(bot_dev *d, uint8_t lun);
int scsi_read_capacity(bot_dev *d, uint8_t lun, uint64_t *num_blocks,
		uint32_t *block_size);
int scsi_read(bot_dev *d, uint8_t lun, uint64_t lba, uint32_t nblocks,
		uint32_t block_size, void *buf);
int scsi_write(bot_dev *d, uint8_t lun, uint64_t lba, uint32_t nblocks,
		uint32_t block_size, const void *buf);
int scsi_sync_cache(bot_dev *d, uint8_t lun);

/* Linux usbfs backend (Android). ctx points to an int file descriptor. */
extern const usb_ops usbfs_ops;

#endif
