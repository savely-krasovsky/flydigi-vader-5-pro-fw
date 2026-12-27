#pragma code_seg(".text.classic_lmp_code.common")
#include "driver/random.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include <string.h>

void random_fill_words(uint8_t *output, uint8_t size)
{
    while (size) {
        uint32_t word = RANDOM_NUMBER;
        uint8_t count = sizeof word;
        if (count > size)
            count = size;
        memcpy(output, &word, count);
        delay(10);
        output += count;
        size -= count;
    }
}
