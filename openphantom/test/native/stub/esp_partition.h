// SPDX-License-Identifier: MIT
// The part of the flash interface that src/GameArchive.cpp and src/GameJournal.cpp use; test_archive.cpp and test_journal.cpp are the flash.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct esp_partition_t { uint32_t size; };
using spi_flash_mmap_handle_t = int;
enum { ESP_OK, ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, SPI_FLASH_MMAP_DATA };
const esp_partition_t* esp_partition_find_first(int, int, const char*);
int esp_partition_mmap(const esp_partition_t*, size_t, size_t, int, const void**, int*);
int esp_partition_erase_range(const esp_partition_t*, size_t, size_t);
int esp_partition_read(const esp_partition_t*, size_t, void*, size_t);
int esp_partition_write(const esp_partition_t*, size_t, const void*, size_t);
