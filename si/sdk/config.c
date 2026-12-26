/* Public SDK configuration symbols. The image uses Classic and LE, keeps
 * failed assertions in the interrupt lock and has logging disabled. */
enum { CLASSIC = 1, LOW_ENERGY = 2 };
const int config_asser = 1;
const int config_btctler_modules = CLASSIC | LOW_ENERGY;

void log_print(int level, const char *tag, const char *format, ...)
{
    (void)level;
    (void)tag;
    (void)format;
}
