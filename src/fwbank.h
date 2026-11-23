/*
 * Copyright (C) 2024 iopsys Software Solutions AB
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License version 2.1
 * as published by the Free Software Foundation
 *
 *	  Author: Amin Ben Romdhane <amin.benromdhane@iopsys.eu>
 *
 */

#ifndef __FWBANK_H
#define __FWBANK_H

enum {
	BANK_NAME,
	BANK_ID,
	BANK_ACTIVE,
	BANK_BOOT,
	BANK_UPGRADE,
	BANK_FWVER,
	BANK_SWVER,
	BANK_OMCI_SWVER,
	BANK_STATUS,
	__BANK_MAX
};

extern struct blobmsg_policy sysmngr_dump_policy[];
extern struct blobmsg_policy sysmngr_bank_policy[__BANK_MAX];

struct blob_buf *sysmngr_fwbank_dump(void);
bool sysmngr_fwbank_set_bootbank(uint32_t bank_id);

void sysmngr_fwbank_refresh_global_dump(void);

int sysmngr_register_fwbank(struct ubus_context *ubus_ctx);
int sysmngr_unregister_fwbank(struct ubus_context *ubus_ctx);

int fill_fwbank_dump(void);
int sysmngr_init_fwbank_dump(struct ubus_context *ubus_ctx);
int sysmngr_clean_fwbank_dump(struct ubus_context *ubus_ctx);

#ifdef SYSMNGR_FWBANK_UBUS_SUPPORT
void sysmngr_process_sysupgrade(struct ubus_context *ctx, struct ubus_event_handler *ev,
				const char *type, struct blob_attr *msg);
#endif
#endif //__FWBANK_H
