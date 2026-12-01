// libFuzzer harness for OneLife's on-disk database formats (server/):
//   -DFUZZ_LINEARDB3 : LINEARDB3 (map.db, biome.db, ... -- the live server DBs)
//   otherwise        : first input byte selects KISSDB (even) or STACKDB (odd),
//                      the legacy formats read by the dbConvert / curse tools.
// The input is written as the DB file, opened through the format's public
// open call (with the sizes the server uses for map.db: 16-byte keys, 4-byte
// values; the caller's key/value buffers are always that size), then every
// record is iterated, one get and one put are done, and it is closed.
//
// State: one scratch dir (mkdtemp under $TMPDIR, created once); the DB file
// is recreated from the input on every call.

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#ifdef FUZZ_LINEARDB3
#include "OneLife/server/lineardb3.h"
#else
#include "OneLife/server/kissdb.h"
#include "OneLife/server/stackdb.h"
#endif

static const char *kPath = "fuzz.db";

// key/value sizes passed to every *_open call (map.db's). The buffers are
// sized from these, as the server sizes its own, never from the file header:
// KISSDB_open replaces its sizes with the header's on an existing file, and
// a header that disagrees is then the library's problem, not the caller's.
static const unsigned int kKeySize = 16;
static const unsigned int kValueSize = 4;

// scratch dir; entered only for the duration of one input (fchdir back after,
// so libFuzzer's own relative paths -- corpus dirs, artifacts -- keep working)
static char *scratchDir = NULL;

static int enterScratch() {
    int fd = open( ".", O_RDONLY | O_DIRECTORY );
    if( fd < 0 || chdir( scratchDir ) != 0 ) abort();
    return fd;
    }

static void leaveScratch( int inFD ) {
    if( fchdir( inFD ) != 0 ) abort();
    close( inFD );
    }

extern "C" int LLVMFuzzerInitialize( int *argc, char ***argv ) {
    const char *tmp = getenv( "TMPDIR" );
    if( tmp == NULL || tmp[0] == '\0' ) tmp = "/tmp";
    char *templ = (char*)malloc( strlen( tmp ) + 32 );
    sprintf( templ, "%s/oldb-XXXXXX", tmp );
    if( mkdtemp( templ ) == NULL ) abort();
    scratchDir = templ;
    return 0;
    }

static void writeInput( const uint8_t *data, size_t size ) {
    FILE *f = fopen( kPath, "wb" );
    if( f == NULL ) abort();
    if( size > 0 ) fwrite( data, 1, size, f );
    fclose( f );
    }

// a key derived from the input, keySize bytes
static void fillKey( uint8_t *key, size_t keySize,
                     const uint8_t *data, size_t size ) {
    for( size_t i = 0; i < keySize; i++ ) {
        key[i] = size ? data[ ( i * 7 ) % size ] : (uint8_t)i;
        }
    }

static int runOne( const uint8_t *data, size_t size ) {
#ifdef FUZZ_LINEARDB3
    writeInput( data, size );
    LINEARDB3 db;
    if( LINEARDB3_open( &db, kPath, 0, 16, kKeySize, kValueSize ) != 0 ) {
        unlink( kPath );
        return 0;
        }
    uint8_t *k = (uint8_t*)malloc( kKeySize + 1 );
    uint8_t *v = (uint8_t*)malloc( kValueSize + 1 );
    LINEARDB3_Iterator it;
    LINEARDB3_Iterator_init( &db, &it );
    while( LINEARDB3_Iterator_next( &it, k, v ) > 0 );
    fillKey( k, kKeySize, data, size );
    LINEARDB3_get( &db, k, v );
    memset( v, 0x5a, kValueSize );
    LINEARDB3_put( &db, k, v );
    LINEARDB3_get( &db, k, v );
    LINEARDB3_close( &db );
    free( k );
    free( v );
#else
    if( size < 1 ) return -1;
    char useStack = data[0] & 1;
    writeInput( data + 1, size - 1 );
    if( !useStack ) {
        KISSDB db;
        if( KISSDB_open( &db, kPath, KISSDB_OPEN_MODE_RDWR, 1024, kKeySize, kValueSize )
            != 0 ) {
            unlink( kPath );
            return 0;
            }
        uint8_t *k = (uint8_t*)malloc( kKeySize + 1 );
        uint8_t *v = (uint8_t*)malloc( kValueSize + 1 );
        KISSDB_Iterator it;
        KISSDB_Iterator_init( &db, &it );
        while( KISSDB_Iterator_next( &it, k, v ) > 0 );
        fillKey( k, kKeySize, data, size );
        KISSDB_get( &db, k, v );
        memset( v, 0x5a, kValueSize );
        KISSDB_put( &db, k, v );
        KISSDB_close( &db );
        free( k );
        free( v );
        }
    else {
        STACKDB db;
        if( STACKDB_open( &db, kPath, 0, 1024, kKeySize, kValueSize ) != 0 ) {
            unlink( kPath );
            return 0;
            }
        uint8_t *k = (uint8_t*)malloc( kKeySize + 1 );
        uint8_t *v = (uint8_t*)malloc( kValueSize + 1 );
        STACKDB_Iterator it;
        STACKDB_Iterator_init( &db, &it );
        while( STACKDB_Iterator_next( &it, k, v ) > 0 );
        fillKey( k, kKeySize, data, size );
        STACKDB_get( &db, k, v );
        memset( v, 0x5a, kValueSize );
        STACKDB_put( &db, k, v );
        STACKDB_close( &db );
        free( k );
        free( v );
        }
#endif
    unlink( kPath );
    return 0;
    }

extern "C" int LLVMFuzzerTestOneInput( const uint8_t *data, size_t size ) {
    int fd = enterScratch();
    int r = runOne( data, size );
    leaveScratch( fd );
    return r;
    }
