// Known-answer functional test for the code the fuzz targets exercise (OneLife
// ships no unit-test suite).  Built by mayhem/build.sh with normal flags; run by
// mayhem/test.sh, which counts the "PASS <name>" / "FAIL <name>" lines.
//
//  - content banks: load fixture objects + a transition + categories through
//    the same init sequence as OneLifeServer, then check parsed values;
//  - LINEARDB3 / KISSDB / STACKDB: write records, close, reopen, read back.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "OneLife/gameSource/objectBank.h"
#include "OneLife/gameSource/transitionBank.h"
#include "OneLife/gameSource/categoryBank.h"
#include "OneLife/gameSource/animationBank.h"
#include "OneLife/server/lineardb3.h"
#include "OneLife/server/kissdb.h"
#include "OneLife/server/stackdb.h"

#include "fixture_objects.h"

static int failures = 0;

static void check( const char *inName, bool inOK ) {
    printf( "%s %s\n", inOK ? "PASS" : "FAIL", inName );
    if( !inOK ) failures++;
    }

static void writeFile( const char *inPath, const char *inBody ) {
    FILE *f = fopen( inPath, "wb" );
    if( f == NULL ) { perror( inPath ); exit( 2 ); }
    fputs( inBody, f );
    fclose( f );
    }

static void testBanks() {
    mkdir( "objects", 0700 );
    mkdir( "transitions", 0700 );
    mkdir( "categories", 0700 );
    mkdir( "animations", 0700 );
    char path[256];
    for( size_t i = 0;
         i < sizeof( kFixtureObjects ) / sizeof( kFixtureObjects[0] ); i++ ) {
        snprintf( path, sizeof( path ), "objects/%s", kFixtureObjects[i].name );
        writeFile( path, kFixtureObjects[i].body );
        }
    // bare hand (0) + Duplicate Lock and Key (1002) -> Key (917) + Lock Blank (904)
    writeFile( "transitions/0_1002.txt",
               "917 904 0 0.000000 0.000000 0 0 0 1 0 0" );
    writeFile( "categories/1012.txt", "parentID=1012\nnumObjects=2\n291\n1011" );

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

    ObjectRecord *o = getObject( 917, true );
    check( "object_917_loaded", o != NULL && o->id == 917 );
    check( "object_917_description_prefix",
           o != NULL && strncmp( o->description, "Key", 3 ) == 0 );
    o = getObject( 1002, true );
    check( "object_1002_description",
           o != NULL &&
           strncmp( o->description, "Duplicate Lock and Key", 22 ) == 0 );
    check( "object_missing_is_null", getObject( 77777, true ) == NULL );
    printf( "maxID=%d desc917=[%s]\n", getMaxObjectID(), getObject( 917, true ) ? getObject( 917, true )->description : "" );
    check( "max_object_id", getMaxObjectID() >= 4937 );

    TransRecord *t = getTrans( 0, 1002 );
    check( "trans_0_1002_exists", t != NULL );
    check( "trans_0_1002_result",
           t != NULL && t->newActor == 917 && t->newTarget == 904 );
    check( "trans_absent", getTrans( 917, 917 ) == NULL );

    CategoryRecord *c = getCategory( 1012 );
    check( "category_1012",
           c != NULL && c->objectIDSet.size() == 2 &&
           c->objectIDSet.getElementDirect( 0 ) == 291 &&
           c->objectIDSet.getElementDirect( 1 ) == 1011 );

    freeTransBank();
    freeCategoryBank();
    freeObjectBank();
    freeAnimationBank();
    }

static void key16( unsigned char *k, unsigned int i ) {
    memset( k, 0, 16 );
    memcpy( k, &i, sizeof( i ) );
    k[15] = 0xA5;
    }

static void testLinearDB3() {
    unlink( "l3.db" );
    LINEARDB3 db;
    check( "lineardb3_create", LINEARDB3_open( &db, "l3.db", 0, 64, 16, 4 ) == 0 );
    unsigned char k[16];
    for( unsigned int i = 0; i < 500; i++ ) {
        key16( k, i );
        unsigned int v = i * 3 + 1;
        LINEARDB3_put( &db, k, &v );
        }
    LINEARDB3_close( &db );
    check( "lineardb3_reopen", LINEARDB3_open( &db, "l3.db", 0, 64, 16, 4 ) == 0 );
    check( "lineardb3_count", db.numRecords == 500 );
    bool allOK = true;
    for( unsigned int i = 0; i < 500; i++ ) {
        key16( k, i );
        unsigned int v = 0;
        if( LINEARDB3_get( &db, k, &v ) != 0 || v != i * 3 + 1 ) allOK = false;
        }
    check( "lineardb3_get_all", allOK );
    key16( k, 9999 );
    unsigned int v;
    check( "lineardb3_get_missing", LINEARDB3_get( &db, k, &v ) == 1 );
    LINEARDB3_Iterator it;
    LINEARDB3_Iterator_init( &db, &it );
    unsigned int n = 0, sum = 0;
    unsigned char kk[16];
    while( LINEARDB3_Iterator_next( &it, kk, &v ) > 0 ) { n++; sum += v; }
    check( "lineardb3_iterate", n == 500 && sum == 3 * ( 499 * 500 / 2 ) + 500 );
    LINEARDB3_close( &db );
    }

static void testKissDB() {
    unlink( "k.db" );
    KISSDB db;
    check( "kissdb_create",
           KISSDB_open( &db, "k.db", KISSDB_OPEN_MODE_RWCREAT, 128, 16, 4 ) == 0 );
    unsigned char k[16];
    for( unsigned int i = 0; i < 300; i++ ) {
        key16( k, i );
        unsigned int v = i ^ 0x1234;
        KISSDB_put( &db, k, &v );
        }
    KISSDB_close( &db );
    check( "kissdb_reopen",
           KISSDB_open( &db, "k.db", KISSDB_OPEN_MODE_RDWR, 128, 16, 4 ) == 0 );
    bool allOK = true;
    for( unsigned int i = 0; i < 300; i++ ) {
        key16( k, i );
        unsigned int v = 0;
        if( KISSDB_get( &db, k, &v ) != 0 || v != ( i ^ 0x1234 ) ) allOK = false;
        }
    check( "kissdb_get_all", allOK );
    KISSDB_Iterator it;
    KISSDB_Iterator_init( &db, &it );
    unsigned int n = 0, v;
    unsigned char kk[16];
    while( KISSDB_Iterator_next( &it, kk, &v ) > 0 ) n++;
    check( "kissdb_iterate", n == 300 );
    KISSDB_close( &db );
    }

static void testStackDB() {
    unlink( "s.db" );
    STACKDB db;
    check( "stackdb_create", STACKDB_open( &db, "s.db", 0, 64, 16, 4 ) == 0 );
    unsigned char k[16];
    for( unsigned int i = 0; i < 200; i++ ) {
        key16( k, i );
        unsigned int v = i + 7;
        STACKDB_put( &db, k, &v );
        }
    STACKDB_close( &db );
    check( "stackdb_reopen", STACKDB_open( &db, "s.db", 0, 64, 16, 4 ) == 0 );
    bool allOK = true;
    for( unsigned int i = 0; i < 200; i++ ) {
        key16( k, i );
        unsigned int v = 0;
        if( STACKDB_get( &db, k, &v ) != 0 || v != i + 7 ) allOK = false;
        }
    check( "stackdb_get_all", allOK );
    STACKDB_close( &db );
    }

int main() {
    const char *tmp = getenv( "TMPDIR" );
    if( tmp == NULL || tmp[0] == '\0' ) tmp = "/tmp";
    char templ[512];
    snprintf( templ, sizeof( templ ), "%s/oloracle-XXXXXX", tmp );
    if( mkdtemp( templ ) == NULL || chdir( templ ) != 0 ) return 2;
    testBanks();
    testLinearDB3();
    testKissDB();
    testStackDB();
    printf( "DONE failures=%d\n", failures );
    return failures ? 1 : 0;
    }
