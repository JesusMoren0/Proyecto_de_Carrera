#ifndef VALIDACION_H
#define VALIDACION_H

#include <stdio.h>
#include <string.h>
#include <esp_log.h>
#include "cJSON.h"

static bool validar_offline(uint64_t uid) {
    FILE *f = fopen("/spiffs/usuarios.json", "r");
    if(!f) {
        ESP_LOGW("OFFLINE", "Sin base de datos local");
        return false;
    }

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(fsize <= 0 || fsize > 50000) {
        fclose(f);
        return false;
    }

    char *json_str = malloc(fsize + 1);
    if(!json_str) {
        fclose(f);
        return false;
    }

    fread(json_str, 1, fsize, f);
    fclose(f);
    json_str[fsize] = '\0';

    cJSON *json = cJSON_Parse(json_str);
    free(json_str);
    if (!json) {
        return false;
    }

    cJSON *usuarios = cJSON_GetObjectItem(json, "usuarios");
    if(!usuarios) {
        cJSON_Delete(json);
        return false;
    }

    char uid_str[32];
    snprintf(uid_str, sizeof(uid_str), "%llu", uid);

    bool found = false;
    cJSON *usuario = NULL;

    cJSON_ArrayForEach(usuario, usuarios) {
        cJSON *uid_item = cJSON_GetObjectItem(usuario, "uid");
        if(uid_item && strcmp(uid_item->valuestring, uid_str) == 0) {
            found = true;
            break;
        }
    }

    cJSON_Delete(json);
    return found;
}

#endif