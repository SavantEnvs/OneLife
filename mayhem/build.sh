#!/usr/bin/env bash
# mayhem/build.sh — build OneLife's fuzz harnesses and the oracle test.
#
# OneLife's server/gameSource code builds against jasonrohrer/minorGems, which
# the Dockerfile caches (pinned commit) at /opt/toolchains/deps/minorGems-<sha>/src.
# Upstream's include root is the PARENT of the OneLife and minorGems checkouts
# (`#include "minorGems/..."`, `-I../..` from server/), so we recreate that layout
# under mayhem/build/inc with two symlinks.
#
# The library is upstream's own server link set (server/makeFileList: LAYER_SOURCE
# + NEEDED_MINOR_GEMS_OBJECTS), with server.cpp's main() renamed so the server's
# own stubs (sprite/sound bank shims) link in; compiled twice: sanitized + DWARF 3
# for the harnesses, and with upstream's normal flags for the oracle test.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${MINORGEMS_DIR:=/opt/toolchains/deps/minorGems-ded17a7c524abdb0fb73733b4b246307189b8c72/src}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS

cd "$SRC"
B="$SRC/mayhem/build"
mkdir -p "$B/inc"
ln -sfn "$SRC" "$B/inc/OneLife"
ln -sfn "$MINORGEMS_DIR/minorGems" "$B/inc/minorGems"
INC="-I$B/inc -I$SRC/mayhem/harnesses"
# upstream's server compile flags (minorGems/game/platforms/SDL/Makefile.common), minus -g/-O0
COMMON="-DLINUX -w"

LAYER="server/server.cpp server/map.cpp gameSource/transitionBank.cpp gameSource/categoryBank.cpp
gameSource/objectBank.cpp gameSource/animationBank.cpp gameSource/ageControl.cpp gameSource/folderCache.cpp
gameSource/SoundUsage.cpp gameSource/objectMetadata.cpp gameSource/GridPos.cpp commonSource/fractalNoise.cpp
commonSource/sayLimit.cpp gameSource/settingsToggle.cpp server/kissdb.cpp server/lineardb3.cpp server/stackdb.cpp
server/lifeLog.cpp server/foodLog.cpp server/backup.cpp server/triggers.cpp server/dbCommon.cpp server/playerStats.cpp
server/lineageLog.cpp server/failureLog.cpp server/names.cpp server/monument.cpp server/lineageLimit.cpp
server/curses.cpp server/curseLog.cpp server/spiral.cpp server/objectSurvey.cpp server/language.cpp
server/familySkipList.cpp server/lifeTokens.cpp server/fitnessScore.cpp server/CoordinateTimeTracking.cpp
server/arcReport.cpp server/curseDB.cpp server/trustDB.cpp server/eveMovingGrid.cpp server/specialBiomes.cpp
server/cravings.cpp server/offspringTracker.cpp server/ipBanList.cpp server/ahapGate.cpp
server/periodicPlacements.cpp server/timeLogger.cpp"
MG="io/linux/TypeIOLinux.cpp util/stringUtils.cpp util/StringBufferOutputStream.cpp io/file/linux/PathLinux.cpp
system/unix/TimeUnix.cpp system/linux/ThreadLinux.cpp system/linux/MutexLockLinux.cpp util/TranslationManager.cpp
network/linux/SocketLinux.cpp network/linux/HostAddressLinux.cpp network/linux/SocketClientLinux.cpp
network/linux/SocketServerLinux.cpp network/linux/SocketPollLinux.cpp network/NetworkFunctionLocks.cpp
network/LookupThread.cpp network/web/WebRequest.cpp network/web/WebRequestCompletionThread.cpp network/web/URLUtils.cpp
util/SettingsManager.cpp system/FinishedSignalThread.cpp crypto/hashes/sha1.cpp formats/encodingUtils.cpp
io/file/unix/DirectoryUnix.cpp util/log/Log.cpp util/log/AppLog.cpp util/log/FileLog.cpp util/log/PrintLog.cpp
util/printUtils.cpp game/doublePair.cpp util/StringTree.cpp util/crc32.cpp"

# build_lib <variant> <project compiler> <project flags> <sources...>: compile into
# $B/<variant>/libonelife.a.  minorGems is a dependency (SPEC 6.2 item 19): it is
# built with plain $CXX, uninstrumented (no sanitizers/coverage), with DWARF 3.
build_lib() {
  local v="$1" pcxx="$2" flags="$3"; shift 3
  local od="$B/$v"
  rm -rf "$od"; mkdir -p "$od"
  for f in "$@"; do echo "$f"; done \
  | PCXX="$pcxx" FLAGS="$flags" MGFLAGS="$DEBUG_FLAGS -O1" OD="$od" INC="$INC" COMMON="$COMMON" \
    xargs -P "$MAYHEM_JOBS" -L1 bash -c '
      src="$1"; o="$OD/$(echo "$src" | sed "s|/|_|g").o"
      extra=""; case "$src" in */server/server.cpp) extra="-Dmain=onelife_server_main";; esac
      case "$src" in */minorGems/*) c="$CXX"; f="$MGFLAGS";; *) c="$PCXX"; f="$FLAGS";; esac
      $c $COMMON $f $extra $INC -c "$src" -o "$o"' _
  ar rcs "$od/libonelife.a" "$od"/*.o
}
ALL_SRC="$(for f in $LAYER; do echo "$SRC/$f"; done; for f in $MG; do echo "$B/inc/minorGems/$f"; done)"
H="$SRC/mayhem/harnesses"

# 1) libFuzzer targets over the DB formats: the three standalone DB sources,
#    sanitized + SanCov (fuzzer-no-link) + DWARF 3.
build_lib db "$CXX" "$SANITIZER_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link -O1" \
    "$SRC/server/lineardb3.cpp" "$SRC/server/kissdb.cpp" "$SRC/server/stackdb.cpp"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$B/standalone_main.o"
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$B/lsan_off.o"
link_db() {
  local name="$1"; shift
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link $COMMON "$@" $INC \
      -c "$H/fuzz_db.cpp" -o "$B/$name.o"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$B/$name.o" "$B/lsan_off.o" \
      "$B/db/libonelife.a" -o "$SRC/$name"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$B/$name.o" "$B/standalone_main.o" "$B/lsan_off.o" \
      "$B/db/libonelife.a" -o "$SRC/$name-standalone"
}
link_db fuzz_lineardb3 -DFUZZ_LINEARDB3
link_db fuzz_kissdb

# 2) AFL file-input targets over the content banks.  The banks are one-shot per
#    process (free*Bank() does not reset their record lists, so a second init in
#    the same process reads freed records), so each input needs a fresh process:
#    AFL's fork server gives that.  Whole server link set, afl-clang-fast++ +
#    ASan/UBSan + DWARF 3; the binary is its own reproducer (no -standalone).
build_lib afl afl-clang-fast++ "$SANITIZER_FLAGS $DEBUG_FLAGS -O1" $ALL_SRC
afl-clang-fast++ $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$B/lsan_off_afl.o"
for t in objects:objectbank transitions:transbank categories:categorybank animations:animbank; do
  d="${t%%:*}"; n="${t##*:}"
  afl-clang-fast++ $SANITIZER_FLAGS $DEBUG_FLAGS -O1 $COMMON -DFUZZ_DIR="\"$d\"" $INC \
      "$H/fuzz_banks.cpp" "$B/lsan_off_afl.o" "$B/afl/libonelife.a" -lpthread -o "$SRC/fuzz_$n"
done

# 3) oracle test: the same link set with normal flags
build_lib normal "$CXX" "-O1 $COVERAGE_FLAGS" $ALL_SRC
$CXX -O1 $COVERAGE_FLAGS $COMMON $INC "$H/oracle.cpp" "$B/normal/libonelife.a" -lpthread \
    -o "$SRC/mayhem/build/onelife_oracle"
