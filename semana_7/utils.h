#ifndef UTILS_H
#define UTILS_H

#include <stddef.h>
#include <stdint.h>

// Lee un archivo binario completo a memoria.
// Devuelve puntero al buffer y pone el tamaño en *out_size.
// Devuelve NULL si falla. Se libera con free(...).
uint8_t* read_file_to_buffer(const char *filename, size_t *out_size);

// Escribe un buffer binario a un archivo, sobrescribiéndolo.
// Devuelve 0 si ok, -1 si error.
int write_buffer_to_file(const char *filename, const uint8_t *data, size_t size);

// Convierte datos binarios a una cadena hex (2 caracteres por byte).
// out_hex debe tener espacio de al menos (bin_len*2 + 1).
void bin_to_hex(const uint8_t *bin, size_t bin_len, char *out_hex);

// Convierte una cadena hex a binario.
// Retorna la cantidad de bytes decodificados o -1 si hay error.
int hex_to_bin(const char *hex_str, uint8_t *out_bin, size_t bin_capacity);

#endif
