/*
 * Copyright (C) 2026 iopsys Software Solutions AB
 *
 * See LICENSE file for license related information.
 */

#include "utils.h"
#include "device.h"

static char root_dm_version[32] = {0};

void sysmngr_device_init(void)
{
	json_object *root = json_object_from_file(DATAMODEL_FILE);
	json_object *version = NULL;

	if (json_object_object_get_ex(root, "root_datamodel_version", &version))
		DM_STRNCPY(root_dm_version, json_object_get_string(version), sizeof(root_dm_version));
	else
		BBF_ERR("No root_datamodel_version in %s", DATAMODEL_FILE);

	json_object_put(root);
}

/*************************************************************
* COMMON FUNCTIONS
**************************************************************/
static void _exec_reboot(const void *arg1, void *arg2)
{
	struct bbfdm_ctx d_ctx = {0};
	struct blob_buf bb = {0};

	bbfdm_init_ctx(&d_ctx);
	memset(&bb, 0, sizeof(struct blob_buf));
	blob_buf_init(&bb, 0);

	// Set last_reboot_cause to 'RemoteReboot' because the upcoming reboot will be initiated by USP Operate
	bbfdm_uci_set(&d_ctx, "sysmngr", "reboots", "last_reboot_cause", "RemoteReboot");
	bbfdm_uci_commit_package(&d_ctx, "sysmngr");
	sleep(3);

	bbfdm_ubus_invoke_sync(&d_ctx, "rpc-sys", "reboot", bb.head, 5000, NULL, NULL);
	sleep(30); // Wait for reboot to happen

	BBF_ERR("Reboot call failed with rpc-sys, trying again with system");
	bbfdm_ubus_invoke_sync(&d_ctx, "system", "reboot", bb.head, 5000, NULL, NULL);
	sleep(30); // Wait for reboot

	BBF_ERR("Reboot call failed!!!");

	// Set last_reboot_cause to empty because there is a problem in the system reboot
	bbfdm_uci_set(&d_ctx, "sysmngr", "reboots", "last_reboot_cause", "");
	bbfdm_uci_commit_package(&d_ctx, "sysmngr");
	bbfdm_free_ctx(&d_ctx);
	blob_buf_free(&bb);
}

static void _exec_factoryreset(const void *arg1, void *arg2)
{
	struct bbfdm_ctx d_ctx = {0};
	struct blob_buf bb = {0};

	bbfdm_init_ctx(&d_ctx);
	memset(&bb, 0, sizeof(struct blob_buf));
	blob_buf_init(&bb, 0);

	sleep(2);
	bbfdm_ubus_invoke_sync(&d_ctx, "rpc-sys", "factory", bb.head, 5000, NULL, NULL);
	sleep(5); // Wait for reboot to happen

	BBF_ERR("FactoryReset via rpc-sys failed, trying defaultreset");
	bbfdm_free_ctx(&d_ctx);
	blob_buf_free(&bb);

	dmcmd_no_wait("/sbin/defaultreset", 0);
	sleep(5); // Wait for reboot to happen
	BBF_ERR("FactoryReset call failed!!!");
}

/*************************************************************
* GET & SET PARAM
**************************************************************/
static int get_Device_RootDataModelVersion(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	*value = dmstrdup(root_dm_version);
	return 0;
}

/*************************************************************
* OPERATE COMMANDS
**************************************************************/
static int operate_Device_Reboot(char *refparam, struct dmctx *ctx, void *data, char *instance, char *value, int action)
{
	int res = bbfdm_task_fork(_exec_reboot, NULL, NULL, NULL);
	if (res) bbfdm_set_fault_message(ctx, "Reboot: ubus 'system reboot' method doesn't exist");
	return !res ? 0 : USP_FAULT_COMMAND_FAILURE;
}

static int operate_Device_FactoryReset(char *refparam, struct dmctx *ctx, void *data, char *instance, char *value, int action)
{
	int res = bbfdm_task_fork(_exec_factoryreset, NULL, NULL, NULL);
	if (res) bbfdm_set_fault_message(ctx, "FactoryReset: '/sbin/defaultreset' command doesn't exist");
	return !res ? 0 : USP_FAULT_COMMAND_FAILURE;
}

/**********************************************************************************************************************************
*                                            OBJ & LEAF DEFINITION
***********************************************************************************************************************************/
/* *** Device. *** */
DMLEAF tDeviceParams[] = {
/* PARAM, permission, type, getvalue, setvalue, bbfdm_type*/
{"RootDataModelVersion", &DMREAD, DMT_STRING, get_Device_RootDataModelVersion, NULL, BBFDM_BOTH},
{"Reboot()", &DMSYNC, DMT_COMMAND, NULL, operate_Device_Reboot, BBFDM_USP},
{"FactoryReset()", &DMSYNC, DMT_COMMAND, NULL, operate_Device_FactoryReset, BBFDM_USP},
{0}
};
