#include "storage/update.h"
#include "driver/flash.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include <string.h>

#pragma code_seg(".text.update.client")

void update_find_directory(void)
{
    controller.update_directory = 0;
    SdEntry probe;
    unsigned count = sizeof catalog.directory_offsets / sizeof *catalog.directory_offsets;
    for (unsigned i = 0; i < count; i++) {
        unsigned offset = catalog.directory_offsets[i];
        update_read(&probe, offset, sizeof probe);
        update_transform(UINT16_MAX, &probe, 0);
        if (!update_validate(&probe)) {
            controller.update_directory = offset;
            break;
        }
    }
}

void update_read_alignment(void)
{
    SdEntry root;
    flash_read_at(&root, sizeof root, controller.update_directory);
    if (!update_validate(&root))
        controller.update_alignment = root.alignment;
}

enum { PRIMARY = 1, SECONDARY = 2, BOTH = PRIMARY | SECONDARY };
static bool find_images(const SdEntry *entry, SdEntry *primary, SdEntry *secondary)
{
    uint8_t i, found = 0;
    for (i = 0; i < UPDATE_BUFFER / sizeof *entry; i++) {
        if (entry->header_crc != update_entry_crc(&entry->data_crc))
            break;
        if (!memcmp(entry->name, catalog.primary_image, sizeof catalog.primary_image)) {
            memcpy(primary, entry, sizeof *primary);
            found |= PRIMARY;
        } else if (!memcmp(entry->name, catalog.secondary_image, sizeof catalog.secondary_image)) {
            memcpy(secondary, entry, sizeof *secondary);
            found |= SECONDARY;
        }
        if (found == BOTH)
            break;
        ++entry;
    }
    return found == BOTH;
}

/* The two start addresses define the slot size. Each directory length
 * field gives the base of that slot, before its leading header. */
bool update_select_image(uint8_t *buffer, uint32_t *base, uint32_t *size)
{
    update_read(buffer, 0, UPDATE_BUFFER);
    uint16_t offset = 0;
    while (offset < UPDATE_BUFFER) {
        update_transform(UINT16_MAX, buffer + offset, 0);
        offset += sizeof(SdEntry);
    }

    SdEntry primary, secondary;
    if (!find_images((SdEntry *)buffer, &primary, &secondary))
        return false;
    uint32_t start = primary.start;
    if (update_base() > start) {
        if (base)
            *base = primary.size;
    } else if (base) {
        *base = secondary.size;
    }
    if (size)
        *size = secondary.start - primary.start;
    return true;
}
