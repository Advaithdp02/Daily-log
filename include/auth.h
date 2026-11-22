#ifndef AUTH_H
#define AUTH_H

// Initialize authentication
int auth_init(void);

// Get a valid access token
int auth_get_access_token(char *token, int size);

// Refresh expired access token
int auth_refresh_token(void);

// Check whether credentials exist
int auth_credentials_exist(void);

// Start authentication setup
int auth_setup(void);

#endif
