# Windows CE runtime

The C library, SHCL arithmetic helpers, SH3 multiply routine and C99 converter
come from pMail at `bc28467`. They are distributed under the GNU GPL v3. The
converter is in `tools/c99to89.py`. pWhelk builds these sources directly with
the CE SDK and its own Mbed TLS configuration.
