/*
 * Copyright (C) 2026 iopsys Software Solutions AB
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License version 2.1
 * as published by the Free Software Foundation
 *
 */

#include <libbbfdm-api/dmcommon.h>

#include "firmware_security.h"

/* The certificate the firmware signer chain is verified against. The stored
 * value is the linker of Device.Security.Certificate.{i}., which is the path
 * of the certificate file that fwbank reads. Binding one turns enforcement
 * on, clearing it turns enforcement off. */
static int get_DeviceInfoFirmwareSecurity_Certificate(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	char *cert_path = NULL;

	dmuci_get_option_value_string("sysmngr", "firmware_security", "certificate", &cert_path);
	if (DM_STRLEN(cert_path) == 0) {
		*value = dmstrdup("");
		return 0;
	}

	_bbfdm_get_references(ctx, "Device.Security.Certificate.", "Path", cert_path, value);

	return 0;
}

static int set_DeviceInfoFirmwareSecurity_Certificate(char *refparam, struct dmctx *ctx, void *data, char *instance, char *value, int action)
{
	char *allowed_objects[] = {"Device.Security.Certificate.", NULL};
	struct dm_reference reference = {0};

	bbfdm_get_reference_linker(ctx, value, &reference);

	switch (action) {
		case VALUECHECK:
			// An empty value clears the binding, which is how enforcement
			// is turned off, so it is accepted as it is.
			if (DM_STRLEN(value) == 0)
				break;

			if (bbfdm_validate_string(ctx, reference.path, -1, -1, NULL, NULL))
				return FAULT_9007;

			if (dm_validate_allowed_objects(ctx, &reference, allowed_objects))
				return FAULT_9007;

			// A path that resolves to nothing would clear the binding
			// too, but silently, so refuse it rather than de-enforce.
			if (DM_STRLEN(reference.value) == 0)
				return FAULT_9007;

			break;
		case VALUESET:
			// reference.value stays NULL when value is empty
			dmuci_set_value("sysmngr", "firmware_security", "certificate", reference.value ? reference.value : "");
			break;
	}

	return 0;
}

/* *** Device.DeviceInfo.X_<PREFIX>_FirmwareSecurity. *** */
DMLEAF tDeviceInfoFirmwareSecurityParams[] = {
/* PARAM, permission, type, getvalue, setvalue, bbfdm_type, flags*/
{"Certificate", &DMWRITE, DMT_STRING, get_DeviceInfoFirmwareSecurity_Certificate, set_DeviceInfoFirmwareSecurity_Certificate, BBFDM_BOTH, DM_FLAG_REFERENCE},
{0}
};
