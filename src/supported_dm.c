/*
 * Copyright (C) 2021-2026 iopsys Software Solutions AB
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License version 2.1
 * as published by the Free Software Foundation
 *
 *	  Author: Amin Ben Romdhane <amin.benromdhane@iopsys.eu>
 *
 */

#include "utils.h"

struct data_model
{
	struct list_head list;
	int instance;
	char url[256];
	char urn[128];
	char features[256];
};

static LIST_HEAD(g_supported_dm_details);

/* True if the model has no depends, or at least one of the depends files exists */
static bool data_model_supported(json_object *jmodel)
{
	json_object *files = NULL;

	if (!json_object_object_get_ex(jmodel, "depends", &files))
		return true;

	if (!json_object_is_type(files, json_type_array)) {
		BBF_ERR("depends is not an array in %s", DATAMODEL_FILE);
		return false;
	}

	for (size_t i = 0; i < json_object_array_length(files); i++) {
		if (file_exists(json_object_get_string(json_object_array_get_idx(files, i))))
			return true;
	}

	return false;
}

/* Load the supported cwmp data models once, browse and get use the list */
void sysmngr_supported_dm_init(void)
{
	json_object *root = json_object_from_file(DATAMODEL_FILE);
	json_object *jmodels = NULL;

	if (!json_object_object_get_ex(root, "cwmp", &jmodels) || !json_object_is_type(jmodels, json_type_array)) {
		BBF_ERR("No cwmp data models in %s", DATAMODEL_FILE);
		goto end;
	}

	for (size_t i = 0; i < json_object_array_length(jmodels); i++) {
		json_object *jmodel = json_object_array_get_idx(jmodels, i);

		if (!data_model_supported(jmodel))
			continue;

		struct data_model *model = calloc(1, sizeof(struct data_model));
		if (model == NULL)
			break;

		/* Number by file position, so that a skipped model does not renumber the others */
		model->instance = i + 1;
		DM_STRNCPY(model->url, json_object_get_string(json_object_object_get(jmodel, "url")), sizeof(model->url));
		DM_STRNCPY(model->urn, json_object_get_string(json_object_object_get(jmodel, "urn")), sizeof(model->urn));
		DM_STRNCPY(model->features, json_object_get_string(json_object_object_get(jmodel, "features")), sizeof(model->features));
		list_add_tail(&model->list, &g_supported_dm_details);
	}

end:
	json_object_put(root);
}

void sysmngr_supported_dm_clean(void)
{
	struct data_model *model = NULL, *tmp = NULL;

	list_for_each_entry_safe(model, tmp, &g_supported_dm_details, list) {
		list_del(&model->list);
		free(model);
	}
}

/*************************************************************
* ENTRY METHOD
**************************************************************/
int browseDeviceInfoSupportedDataModelInst(struct dmctx *dmctx, DMNODE *parent_node, void *prev_data, char *prev_instance)
{
	struct data_model *model = NULL;

	list_for_each_entry(model, &g_supported_dm_details, list) {
		char *inst = handle_instance_without_section(dmctx, parent_node, model->instance);
		if (DM_LINK_INST_OBJ(dmctx, parent_node, (void *)model, inst) == DM_STOP)
			break;
	}
	return 0;
}

/*************************************************************
* GET & SET PARAM
**************************************************************/
int get_DeviceInfo_SupportedDataModelNumberOfEntries(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	int cnt = get_number_of_entries(ctx, data, instance, browseDeviceInfoSupportedDataModelInst);
	dmasprintf(value, "%d", cnt);
	return 0;
}

static int get_DeviceInfoSupportedDataModel_Alias(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	dmasprintf(value, "cpe-%s", instance);
	return 0;
}

static int set_DeviceInfoSupportedDataModel_Alias(char *refparam, struct dmctx *ctx, void *data, char *instance, char *value, int action)
{
	char *alias = NULL;

	switch (action)	{
		case VALUECHECK:
			get_DeviceInfoSupportedDataModel_Alias(refparam, ctx, data, instance, &alias);
			if (DM_STRCMP(alias, value) != 0) {
				bbfdm_set_fault_message(ctx, "Setting the Alias of SupportedDataModel is not supported");
				return FAULT_9001;
			}
			break;
		case VALUESET:
			break;
	}
	return 0;
}

static int get_DeviceInfoSupportedDataModel_URL(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	*value = dmstrdup(((struct data_model *)data)->url);
	return 0;
}

static int get_DeviceInfoSupportedDataModel_URN(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	*value = dmstrdup(((struct data_model *)data)->urn);
	return 0;
}

static int get_DeviceInfoSupportedDataModel_Features(char *refparam, struct dmctx *ctx, void *data, char *instance, char **value)
{
	*value = dmstrdup(((struct data_model *)data)->features);
	return 0;
}

/**********************************************************************************************************************************
*                                            OBJ & LEAF DEFINITION
***********************************************************************************************************************************/
/* *** Device.DeviceInfo.SupportedDataModel.{i}. *** */
DMLEAF tDeviceInfoSupportedDataModelParams[] = {
/* PARAM, permission, type, getvalue, setvalue, bbfdm_type, version*/
{"Alias", &DMWRITE, DMT_STRING, get_DeviceInfoSupportedDataModel_Alias, set_DeviceInfoSupportedDataModel_Alias, BBFDM_CWMP, DM_FLAG_UNIQUE},
{"URL", &DMREAD, DMT_STRING, get_DeviceInfoSupportedDataModel_URL, NULL, BBFDM_CWMP, DM_FLAG_UNIQUE},
{"URN", &DMREAD, DMT_STRING, get_DeviceInfoSupportedDataModel_URN, NULL, BBFDM_CWMP},
{"Features", &DMREAD, DMT_STRING, get_DeviceInfoSupportedDataModel_Features, NULL, BBFDM_CWMP},
{0}
};
