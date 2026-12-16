"""This app's edits to the staged FUSE tree (tools/fuse/stage-fuse.py).

Each edit replaces `old` with `new` in one file (a path under the staged
root: fuse/... or libspectrum/...). `old` must occur exactly
`count` times (default 1) in the pristine release file, so a FUSE update that
moves the code stops the staging instead of patching the wrong place. Keep
edits small: hooks that call into this app's own code (core/fuse/desktop/,
core/zx/), never logic.

Copyright (C) 2026 Thomas Cherryhomes
SPDX-License-Identifier: GPL-3.0-or-later
"""

import os

EDITS = []


def edit(path, old, new, count=1):
    EDITS.append((path, old, new, count))


def apply_all(tree):
    n = 0
    for path, old, new, count in EDITS:
        full = os.path.join(tree, path)
        with open(full, encoding="latin-1") as f:
            text = f.read()
        found = text.count(old)
        if found != count:
            raise SystemExit(f"stage-fuse: {path}: anchor found {found} times, "
                             f"expected {count}:\n{old}")
        text = text.replace(old, new)
        with open(full, "w", encoding="latin-1") as f:
            f.write(text)
        n += 1
    return n


# ---------------------------------------------------------------------------
# The edits. (Added as the card, the debugger and the adapter need them.)
# ---------------------------------------------------------------------------

# ---- the hooks header, everywhere it is needed --------------------------------

HOOKS = '#include "fngo_hooks.h"\n'

# ---- memory: the FujiNet card answers 0x0000-0x3FFF while its window is in ----
#
# readbyte_internal is a macro straight into FUSE's page table, used for every
# opcode fetch; with the card attached a read below 0x4000 asks the card first
# (fngo_card_read falls back to the page table when the window is out).

edit("fuse/memory_pages.h",
     """#define readbyte_internal( address ) \\
  memory_map_read[ (libspectrum_word)(address) >> MEMORY_PAGE_SIZE_LOGARITHM ].page[ (address) & MEMORY_PAGE_SIZE_MASK ]""",
     """#include "fngo_hooks.h"
#define readbyte_internal( address ) \\
  ( ( fngo_card_on && (libspectrum_word)(address) < 0x4000 ) ? \\
    fngo_card_read( (libspectrum_word)(address) ) : \\
  memory_map_read[ (libspectrum_word)(address) >> MEMORY_PAGE_SIZE_LOGARITHM ].page[ (address) & MEMORY_PAGE_SIZE_MASK ] )""")

edit("fuse/memory_pages.c",
     """  if( address < 0x4000 ) {
    if( opus_active && address >= 0x2800 && address < 0x3800 )
      return opus_read( address );
""",
     """  if( fngo_mem_hooks ) fngo_mem_read_hook( address );

  if( address < 0x4000 ) {
    if( fngo_card_on ) {
      int v = fngo_card_read_maybe( address );
      if( v >= 0 ) return (libspectrum_byte)v;
    }

    if( opus_active && address >= 0x2800 && address < 0x3800 )
      return opus_read( address );
""")

edit("fuse/memory_pages.c",
     """  tstates += 3;

  if( specplus3_bus_active )
    specplus3_bus_memory_write( mapping, tstates, b );
  writebyte_internal( address, b );""",
     """  tstates += 3;

  if( fngo_mem_hooks ) fngo_mem_write_hook( address, b );

  if( specplus3_bus_active )
    specplus3_bus_memory_write( mapping, tstates, b );
  writebyte_internal( address, b );""")

edit("fuse/memory_pages.c",
     """  memory_page *mapping = &memory_map_write[ bank ];
  
  if( spectranet_paged ) {
    /* all writes need to be parsed by the flash rom emulation */""",
     """  memory_page *mapping = &memory_map_write[ bank ];

  if( fngo_card_on && address < 0x4000 && fngo_card_write( address, b ) )
    return;
  
  if( spectranet_paged ) {
    /* all writes need to be parsed by the flash rom emulation */""")

# ---- ports: the card's own, the Kempston on its DE9, the snoops ----

edit("fuse/periph.c",
     """  g_slist_foreach( ports, read_peripheral, &callback_info );
""",
     """  g_slist_foreach( ports, read_peripheral, &callback_info );

  if( fngo_card_on ) {
    libspectrum_byte card_value;
    if( fngo_port_read( port, &card_value ) ) {
      callback_info.value &= card_value;
      callback_info.attached = 0xff;
    }
  }
  if( fngo_port_hooks ) fngo_port_read_hook( port, callback_info.value );
""")

edit("fuse/periph.c", '#include "periph.h"\n', '#include "periph.h"\n' + HOOKS)
edit("fuse/memory_pages.c", '#include "memory_pages.h"\n', '#include "memory_pages.h"\n' + HOOKS)

# ---- the opcode fetch: the card's M1 traps, the debugger --------------------
#
# Two checks in FUSE's per-opcode chain (z80_checks.h): fngo_pre before the
# fetch (the card's traps page the window in; the debugger stops here) and
# fngo_post after it (the card pages out after 0x007C and sees RETN). The
# prefixes' second fetch is an M1 too (fngo_after_fetch below).

edit("fuse/z80/z80_checks.h",
     "SETUP_NEXT( opcode_delay )\n",
     "SETUP_CHECK( fngo_pre, fngo_pre_active )\nSETUP_NEXT( opcode_delay )\n")
edit("fuse/z80/z80_checks.h",
     "SETUP_NEXT( end_opcode )\n",
     "SETUP_CHECK( fngo_post, fngo_post_active )\nSETUP_NEXT( end_opcode )\n")

edit("fuse/z80/z80_ops.c",
     """  opcode_delay:

    contend_read( PC, 4 );""",
     """    CHECK( fngo_pre, fngo_pre_active )
    if( fngo_before_opcode( PC ) ) break;
    END_CHECK

  opcode_delay:

    contend_read( PC, 4 );""")

edit("fuse/z80/z80_ops.c",
     """  end_opcode:
    PC++; R++;""",
     """    CHECK( fngo_post, fngo_post_active )
    fngo_after_fetch( PC, opcode );
    END_CHECK

  end_opcode:
    PC++; R++;""")

edit("fuse/z80/z80_ops.c", '#include "z80_macros.h"\n', '#include "z80_macros.h"\n' + HOOKS)

edit("fuse/z80/opcodes_base.c",
     """	opcode2 = readbyte_internal( PC ); PC++;""",
     """	opcode2 = readbyte_internal( PC ); PC++;
	if( fngo_post_active ) fngo_after_fetch( PC - 1, opcode2 );""",
     count=4)

edit("fuse/periph.c",
     """  callback_info.port = port;
  callback_info.value = b;
  
  g_slist_foreach( ports, write_peripheral, &callback_info );""",
     """  if( fngo_port_hooks ) fngo_port_write_hook( port, b );
  if( fngo_card_on ) fngo_port_write( port, b );

  callback_info.port = port;
  callback_info.value = b;
  
  g_slist_foreach( ports, write_peripheral, &callback_info );""")


# ---- libspectrum: a static library on Windows ---------------------------------
#
# libspectrum.h marks its API dllimport for every consumer on Windows (it only
# ships as a DLL there); this app links it statically everywhere.

edit("libspectrum/libspectrum.h.in",
     """#ifdef LIBSPECTRUM_EXPORTS
#define LIBSPECTRUM_API __declspec( dllexport )
#else				/* #ifdef LIBSPECTRUM_EXPORTS */
#define LIBSPECTRUM_API __declspec( dllimport )
#endif				/* #ifdef LIBSPECTRUM_EXPORTS */""",
     """#if defined LIBSPECTRUM_STATIC
#define LIBSPECTRUM_API
#elif defined LIBSPECTRUM_EXPORTS
#define LIBSPECTRUM_API __declspec( dllexport )
#else				/* #ifdef LIBSPECTRUM_EXPORTS */
#define LIBSPECTRUM_API __declspec( dllimport )
#endif				/* #ifdef LIBSPECTRUM_EXPORTS */""")

# ---- snapshots: a 128K .sna is a 128 here ----
#
# libspectrum calls every 128K .sna a Pentagon (sna.c identify_machine); this
# app has no Pentagon (and no Pentagon ROM), so FUSE fell back to a 48K and the
# program never ran. The format is the 128's as much as the Pentagon's.

edit("libspectrum/sna.c",
     """  case 131103:
  case 147487:
    libspectrum_snap_set_machine( snap, LIBSPECTRUM_MACHINE_PENT );""",
     """  case 131103:
  case 147487:
    libspectrum_snap_set_machine( snap, LIBSPECTRUM_MACHINE_128 );""")

edit("libspectrum/sna.c",
     """  case LIBSPECTRUM_MACHINE_PENT:
    
    for( i=0; i<8; i++ ) {""",
     """  case LIBSPECTRUM_MACHINE_128:
  case LIBSPECTRUM_MACHINE_PENT:
    
    for( i=0; i<8; i++ ) {""")
