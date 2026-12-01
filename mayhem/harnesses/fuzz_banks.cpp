// AFL file-input harness for OneLife's content banks (objects/, transitions/,
// categories/, animations/ text records), through their public init API in
// the same order OneLifeServer's main() uses (server/server.cpp ~20147):
//   initAnimationBank*, initObjectBank*, initCategoryBank*, initTransBank*
//   then freeTransBank/freeCategoryBank/freeObjectBank/freeAnimationBank.
//
// Compiled once per target with -DFUZZ_DIR="<dir>" naming the bank folder the
// fuzzed record is written into.  Input format:
//   <file stem>\n<file body>
// The stem becomes <dir>/<stem>.txt (transition records take their actor /
// target ids and flags from the file name, e.g. 0_1002_LT).  A fixed set of
// object records (fixture_objects.h) is written to objects/ for the non-object
// targets so transitions/categories/animations reference real objects.
//
// State: the banks are one-shot per process (freeObjectBank() etc. do not
// reset their record lists, so re-initialising in one process reads freed
// records), so this is a file-input program, one input per process (AFL fork
// server).  Each run gets its own fresh scratch dir (mkdtemp under $TMPDIR),
// removed afterwards; nothing carries over between inputs.

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>

#include "OneLife/gameSource/objectBank.h"
#include "OneLife/gameSource/transitionBank.h"
#include "OneLife/gameSource/categoryBank.h"
#include "OneLife/gameSource/animationBank.h"

#include "fixture_objects.h"

#ifndef FUZZ_DIR
#error "define FUZZ_DIR"
#endif

static const char *kDirs[] = { "objects", "transitions", "categories",
                               "animations" };

static void emptyDir( const char *inDir ) {
    DIR *d = opendir( inDir );
    if( d == NULL ) {
        mkdir( inDir, 0700 );
        return;
        }
    struct dirent *e;
    char path[512];
    while( ( e = readdir( d ) ) != NULL ) {
        if( e->d_name[0] == '.' ) continue;
        snprintf( path, sizeof( path ), "%s/%s", inDir, e->d_name );
        unlink( path );
        }
    closedir( d );
    }

static void writeFile( const char *inDir, const char *inName,
                       const uint8_t *inData, size_t inSize ) {
    char path[512];
    snprintf( path, sizeof( path ), "%s/%s", inDir, inName );
    FILE *f = fopen( path, "wb" );
    if( f == NULL ) abort();
    if( inSize > 0 ) fwrite( inData, 1, inSize, f );
    fclose( f );
    }

static int runOne( const uint8_t *data, size_t size ) {
    const uint8_t *nl = (const uint8_t*)memchr( data, '\n', size );
    if( nl == NULL ) return 0;
    size_t stemLen = nl - data;
    // the stem is a file name inside the bank folder: keep it a plain name
    if( stemLen == 0 || stemLen > 64 ) return 0;
    for( size_t i = 0; i < stemLen; i++ ) {
        char c = (char)data[i];
        if( !( ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'z' ) ||
               ( c >= 'A' && c <= 'Z' ) || c == '_' || c == '-' ) ) {
            return 0;
            }
        }
    char name[80];
    memcpy( name, data, stemLen );
    strcpy( name + stemLen, ".txt" );

    for( size_t i = 0; i < sizeof( kDirs ) / sizeof( kDirs[0] ); i++ ) {
        emptyDir( kDirs[i] );
        }
    if( strcmp( FUZZ_DIR, "objects" ) != 0 ) {
        for( size_t i = 0;
             i < sizeof( kFixtureObjects ) / sizeof( kFixtureObjects[0] );
             i++ ) {
            writeFile( "objects", kFixtureObjects[i].name,
                       (const uint8_t*)kFixtureObjects[i].body,
                       strlen( kFixtureObjects[i].body ) );
            }
        }
    writeFile( FUZZ_DIR, name, nl + 1, size - stemLen - 1 );

    char rebuilding;

    initAnimationBankStart( &rebuilding );
    while( initAnimationBankStep() < 1.0 );
    initAnimationBankFinish();

    initObjectBankStart( &rebuilding, true, true );
    while( initObjectBankStep() < 1.0 );
    initObjectBankFinish();

    initCategoryBankStart( &rebuilding );
    while( initCategoryBankStep() < 1.0 );
    initCategoryBankFinish();

    initTransBankStart( &rebuilding, true, true, true, true );
    while( initTransBankStep() < 1.0 );
    initTransBankFinish();

    freeTransBank();
    freeCategoryBank();
    freeObjectBank();
    freeAnimationBank();
    return 0;
    }

int main( int argc, char **argv ) {
    if( argc != 2 ) {
        fprintf( stderr, "usage: %s <input file>\n", argv[0] );
        return 2;
        }
    FILE *f = fopen( argv[1], "rb" );
    if( f == NULL ) { perror( argv[1] ); return 2; }
    uint8_t *data = NULL;
    size_t size = 0, cap = 0, n;
    uint8_t buf[65536];
    while( ( n = fread( buf, 1, sizeof( buf ), f ) ) > 0 ) {
        if( size + n > cap ) {
            cap = ( size + n ) * 2;
            data = (uint8_t*)realloc( data, cap );
            }
        memcpy( data + size, buf, n );
        size += n;
        }
    fclose( f );

    // fresh scratch dir per run (relative paths only: the banks read and write
    // objects/, transitions/, ... in the cwd)
    const char *tmp = getenv( "TMPDIR" );
    if( tmp == NULL || tmp[0] == '\0' ) tmp = "/tmp";
    char templ[4096];
    snprintf( templ, sizeof( templ ), "%s/olbanks-XXXXXX", tmp );
    if( mkdtemp( templ ) == NULL || chdir( templ ) != 0 ) {
        perror( templ );
        return 2;
        }
    runOne( data, size );
    for( size_t i = 0; i < sizeof( kDirs ) / sizeof( kDirs[0] ); i++ ) {
        emptyDir( kDirs[i] );
        rmdir( kDirs[i] );
        }
    if( chdir( ".." ) == 0 ) rmdir( templ );
    free( data );
    return 0;
    }
