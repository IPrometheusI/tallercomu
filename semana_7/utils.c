#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

uint8_t* read_file_to_buffer(const char *filename, size_t *out_size) {
    FILE *fp = fopen(filename, "rb");
    if (!fp) return NULL;

    fseek(fp, 0, SEEK_END);
    long fsize = ftell(fp);
    if (fsize < 0) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);

    uint8_t *buffer = (uint8_t*)malloc(fsize);
    if (!buffer) {
        fclose(fp);
        return NULL;
    }

    size_t read_bytes = fread(buffer, 1, fsize, fp);
    fclose(fp);

    if (read_bytes < (size_t)fsize) {
        free(buffer);
        return NULL;
    }

    *out_size = read_bytes;
    return buffer;
}

int write_buffer_to_file(const char *filename, const uint8_t *data, size_t size) {
    FILE *fp = fopen(filename, "wb");
    if (!fp) return -1;

    size_t written = fwrite(data, 1, size, fp);
    fclose(fp);

    return (written == size) ? 0 : -1;
}

void bin_to_hex(const uint8_t *bin, size_t bin_len, char *out_hex) {
    static const char *hex_digits = "0123456789ABCDEF";
    for (size_t i = 0; i < bin_len; i++) {
        uint8_t b = bin[i];
        out_hex[2*i]   = hex_digits[(b >> 4) & 0x0F];
        out_hex[2*i+1] = hex_digits[b & 0x0F];
    }
    out_hex[2*bin_len] = '\0';
}

int hex_to_bin(const char *hex_str, uint8_t *out_bin, size_t bin_capacity) {
    size_t hex_len = strlen(hex_str);
    if (hex_len % 2 != 0) {
        return -1;  // longitud impar
    }

    size_t bin_len = hex_len / 2;
    if (bin_len > bin_capacity) {
        return -1;  // no cabe
    }

    for (size_t i = 0; i < bin_len; i++) {
        char c1 = hex_str[2*i];
        char c2 = hex_str[2*i + 1];
        if (!isxdigit((unsigned char)c1) || !isxdigit((unsigned char)c2)) {
            return -1;
        }
        unsigned int val = 0;
        sscanf(&hex_str[2*i], "%2x", &val);
        out_bin[i] = (uint8_t)val;
    }

    return (int)bin_len;
}
