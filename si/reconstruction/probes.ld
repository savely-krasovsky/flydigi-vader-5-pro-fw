/* The SDK LTO stage resolves the imports of the component adapters in
 * their original order. The firmware calls the library directly. Drop
 * only the out-of-line test entries. An unexpected call is a link error. */
/DISCARD/ : {
    *.lto.o(.text.ssp_confirm .text.ssp_compare .text.ssp_check .text.ssp_link_key)
    *.lto.o(.text.classic_encryption_key .text.classic_authenticate
            .text.classic_initialization_key .text.classic_combination_key)
}
