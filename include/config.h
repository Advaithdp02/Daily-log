#ifndef CONFIG_H
#define CONFIG_H

int config_init(void);
int config_load(void);

const char *config_get_spreadsheet_id(void);
const char *config_get_sheet_name(void);

const char *config_get_config_dir(void);
const char *config_get_credentials_path(void);
const char *config_get_token_path(void);
const char *config_get_config_path(void);

#endif
