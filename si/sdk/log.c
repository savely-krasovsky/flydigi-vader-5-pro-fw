/* The controller is built without a diagnostic UART. vprintf still
 * parses its format string and returns the character count. */
void log_putbyte(char value)
{
    (void)value;
}
