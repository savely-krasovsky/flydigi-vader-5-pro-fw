/* BR23 places optional SPI code before the clock callbacks. This board
 * links its SPI routines with the application, leaving the overlay empty. */
. = ALIGN(4);
_SPI_CODE_START = .;
KEEP(*(.spi_code))
. = ALIGN(4);
_SPI_CODE_END = .;
ASSERT(_SPI_CODE_START == _SPI_CODE_END, "Unexpected SPI overlay");
clock_clients = .;
KEEP(*(.clock_critical_txt))
clock_clients_end = .;
