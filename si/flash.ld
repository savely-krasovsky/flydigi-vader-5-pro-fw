/* SI 3.6.0.5 maps the SDFILE area at NOR offset 0x3000 to 0x1e00000.
 * The application follows the directory and its loader header. */
__sdfile_bias = 0x1e00000 - 0x3000;
__flash_start = __sdfile_bias + 0x30c0;

/* cfg_tool.bin follows the application. Only the development image
 * assumes it can move to the end of the first protected range. */
PROVIDE(__relocate_cfg = 0);
__flash_limit = __sdfile_bias + (__relocate_cfg ? 0x39000 - 0x370 : 0x3841c);

/* Preserve SI's 838 pages below the interrupt vectors. */
__heap_low_pages = 838;
