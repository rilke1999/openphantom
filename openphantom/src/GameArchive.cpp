// SPDX-License-Identifier: MIT
#include "GameArchive.h"
#include "GameJournal.h"
#include <esp32/rom/crc.h>

using pgn::Record;

RecordPtr copyRecord(const Record& r) {
    auto* c = static_cast<Record*>(malloc(sizeof r));
    if (c) memcpy(c, &r, r.bytes());
    return RecordPtr(c);
}

uint32_t GameArchive::checksum(const Record* r) {
    const size_t from = offsetof(Record, id);
    return crc32_le(0, reinterpret_cast<const uint8_t*>(r) + from, r->bytes() - from);
}
bool GameArchive::valid(const Record* r) {
    return r->magic == MAGIC && r->count <= pgn::MAX_MOVES && r->id && r->id != NEWEST && r->crc == checksum(r);
}
bool GameArchive::blank(uint32_t i) const {
    const auto* w = reinterpret_cast<const uint32_t*>(slot(i));
    for (uint32_t k = 0; k < SLOT / 4; k++) if (w[k] != UINT32_MAX) return false;
    return true;
}

void GameArchive::begin() {
    part_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "spiffs");
    // Another size is another partition table, and the files of another firmware: hands off.
    const void* p = nullptr; spi_flash_mmap_handle_t handle;
    if (!part_ || part_->size != BYTES + GameJournal::SECTORS * SECTOR || esp_partition_mmap(part_, 0, part_->size, SPI_FLASH_MMAP_DATA, &p, &handle) != ESP_OK) {
        Serial.println("WARNING: no space to keep games, see partitions.csv");
        return;
    }
    flash_ = static_cast<const uint8_t*>(p);
    for (uint32_t i = 0; i < SLOTS; i++) {
        if (!valid(slot(i))) continue;
        kept_[i] = true;
        if (slot(i)->id > lastId_) { lastId_ = slot(i)->id; next_ = (i + 1) % SLOTS; }
    }
    Serial.printf("Games kept: %u, the last is number %u\n", (unsigned)kept_.count(), (unsigned)lastId_);
}

void GameArchive::add(RecordPtr r) {
    if (!flash_) return;
    if (!r) { Serial.println("WARNING: a game was not kept, no memory"); return; }
    Record* p = r.release();
    if (xQueueSend(waiting_, &p, 0) == pdTRUE) return;
    Serial.println("WARNING: a game was not kept, too many at once");
    free(p);
}

void GameArchive::flush() {
    Record* p;
    if (xQueueReceive(waiting_, &p, 0) != pdTRUE) return;
    RecordPtr r(p);
    xSemaphoreTake(lock_, portMAX_DELAY);
    r->magic = MAGIC; r->id = lastId_ + 1; r->crc = checksum(p);
    const bool ok = store(*r) || store(*r);           // the second time in another slot
    xSemaphoreGive(lock_);
    if (ok) Serial.printf("Game %u kept, %u half-moves\n", (unsigned)r->id, r->count);
    else Serial.println("ERROR: a game could not be written to flash");
}

bool GameArchive::store(Record& r) {
    // A slot that is neither erased nor valid: the power went while it was written.
    while (next_ % (SECTOR / SLOT) && !blank(next_)) next_ = (next_ + 1) % SLOTS;
    const uint32_t i = next_;
    next_ = (i + 1) % SLOTS;
    if (i % (SECTOR / SLOT) == 0) {                   // even if it looks empty: erasing may have been cut short
        for (uint32_t k = 0; k < SECTOR / SLOT; k++) kept_[i + k] = false;
        if (esp_partition_erase_range(part_, i * SLOT, SECTOR) != ESP_OK) return false;
    }
    if (esp_partition_write(part_, i * SLOT, &r, r.bytes()) != ESP_OK || !valid(slot(i))) return false;
    kept_[i] = true; lastId_ = r.id;
    return true;
}

const Record* GameArchive::look(uint32_t id, bool below) const {
    const Record* best = nullptr;
    for (uint32_t i = 0; i < SLOTS; i++) {
        if (!kept_[i]) continue;
        const Record* s = slot(i);
        if (below ? s->id < id && (!best || s->id > best->id) : s->id > id && (!best || s->id < best->id)) best = s;
    }
    return best;
}
RecordPtr GameArchive::find(uint32_t id, bool below) {
    xSemaphoreTake(lock_, portMAX_DELAY);
    const Record* s = look(id, below);
    RecordPtr r = s ? copyRecord(*s) : nullptr;
    xSemaphoreGive(lock_);
    return r;
}
bool GameArchive::next(Record& r) {
    xSemaphoreTake(lock_, portMAX_DELAY);
    const Record* s = look(r.id, false);
    if (s) memcpy(&r, s, s->bytes());
    xSemaphoreGive(lock_);
    return s;
}
