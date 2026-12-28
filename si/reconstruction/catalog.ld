/* The board tables lead straight into the catalog in the factory image.
 * The standalone links keep the same base for the core_name listener ID. */
.catalog (DEFINED(board_catalog) ? board_catalog : 0x1e14570) : AT(ADDR(.catalog)) {
    catalog = .;
    INCLUDE catalog-fields.ld
    report_catalog_end = .;
    catalog_end = .;
}
ASSERT(report_catalog - catalog == 4108, "BR23 report table offset")
ASSERT(report_catalog_end - report_catalog == 2377, "BR23 report table size")
ASSERT(catalog_end - catalog == 6485, "BR23 catalog size")
