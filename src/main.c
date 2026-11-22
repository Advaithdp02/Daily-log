#include <stdio.h>
#include <string.h>

#include "auth.h"
#include "config.h"

int main(int argc, char *argv[])
{
    config_init();

    if (argc > 1 && strcmp(argv[1], "auth") == 0)
    {
        return auth_setup() == 0 ? 0 : 1;
    }

    if (auth_init() != 0)
    {
        printf("Authentication failed\n");
        return 1;
    }

    printf("Authenticated successfully\n");

    return 0;
}
