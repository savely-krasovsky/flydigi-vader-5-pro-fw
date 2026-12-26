#include "driver/random.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include <string.h>

void random_fill_words(uint8_t *output, uint8_t size)
{
    while (size) {
        uint32_t word = RANDOM_NUMBER;
        uint8_t n = size >= sizeof word ? sizeof word : size;
        memcpy(output, &word, n);
        delay(10);
        output += n;
        size -= n;
    }
}
