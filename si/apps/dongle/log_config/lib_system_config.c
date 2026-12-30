/* The BR23 system library resets on a damaged buffer. SPI and charger
 * assertions stop in cpu_assert_debug with interrupts masked. */
const int config_asser = 0;
const int config_driver_asser = 1;
