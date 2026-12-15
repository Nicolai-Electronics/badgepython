// Extra qstrs for this port, passed to embed.mk via the QSTR_DEFS make
// variable (see build_python.sh). Normally this can stay empty: qstrs used
// by our own sources (components/python/{modules,repl,port,include}) and by
// the extra upstream sources listed in build_python.sh are picked up
// automatically. Only add Q(...) entries here for qstrs that are built at
// runtime from strings that never appear as an MP_QSTR_xxx token.

// Workstream A (REPL): sys.path entries added in repl/mp_repl.c. Like
// upstream's Q(/lib), qstrs containing '/' can't be spelled as a single
// MP_QSTR_xxx token, so they are declared here; MP_QSTR__slash_int etc.
// then refer to them.
Q(/int)
Q(/int/lib)
