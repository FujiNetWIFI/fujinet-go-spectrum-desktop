# The head of libspectrum 1.9.0's generate.pl as its make-perl program writes it
# for this app's configuration (stdint types, zlib, internal WAV PCM, no
# gcrypt, no bzip2) with the system GLib (Linux).
# tools/fuse/stage-fuse.py appends generate.pl.in and runs it with perl -p
# over libspectrum.h.in. Copied from libspectrum's build output:
# GPL-2.0-or-later, Copyright (c) 2002-2003,2015,2021 Philip Kendall, Darren Salt.

if( /LIBSPECTRUM_DEFINE_TYPES/ ) {

  $_ = << "CODE";
#include <stdint.h>

typedef  uint8_t libspectrum_byte;
typedef   int8_t libspectrum_signed_byte;
typedef uint16_t libspectrum_word;
typedef  int16_t libspectrum_signed_word;
typedef uint32_t libspectrum_dword;
typedef  int32_t libspectrum_signed_dword;
typedef uint64_t libspectrum_qword;
typedef  int64_t libspectrum_signed_qword;
CODE
}

if( /LIBSPECTRUM_GLIB_REPLACEMENT/ ) {

  $_ = "#define LIBSPECTRUM_HAS_GLIB_REPLACEMENT 0\n"
}

if( /LIBSPECTRUM_INCLUDE_GCRYPT/ ) {

  $_ = '';

}

if( /LIBSPECTRUM_SIGNATURE_PARAMETERS/ ) {

  $_ = "/* Signature parameters not stored as libgcrypt is not present */
";

}

if( /LIBSPECTRUM_CAPABILITIES/ ) {

  $_ = << "CODE";

/* we support snapshots etc. requiring zlib (e.g. compressed szx) */
#define	LIBSPECTRUM_SUPPORTS_ZLIB_COMPRESSION	(1)

/* zlib (de)compression routines */

LIBSPECTRUM_API libspectrum_error
libspectrum_zlib_inflate( const libspectrum_byte *gzptr, size_t gzlength,
			  libspectrum_byte **outptr, size_t *outlength );

LIBSPECTRUM_API libspectrum_error
libspectrum_zlib_compress( const libspectrum_byte *data, size_t length,
			   libspectrum_byte **gzptr, size_t *gzlength );


/* we support wav files */
/* LIBSPECTRUM_SUPPORTS_AUDIOFILE is deprecated; use LIBSPECTRUM_SUPPORTS_WAV instead. */
#define	LIBSPECTRUM_SUPPORTS_AUDIOFILE	(1)
#define	LIBSPECTRUM_SUPPORTS_WAV	(1)

CODE
}

