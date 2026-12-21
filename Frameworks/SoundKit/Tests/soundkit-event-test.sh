#!/bin/sh
# Exercise an NXTSound event sound through playback, replay, pause, and resume.
# Requires GNUstep GUI's NSSound plug-ins and a usable audio output.
# To run silently with the libao AudioOutput plug-in, select its null driver
# in the test account's libao configuration before running this script.
set -eu

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 SOUNDKIT_LIBRARY_DIR SOUND_FILE" >&2
    echo "Pass a directory containing libSoundKit.so and a Headers subdirectory." >&2
    exit 2
fi

soundkit=$(cd "$1" && pwd -P)
sound_file=$2
if [ ! -f "$soundkit/libSoundKit.so" ] ||
   [ ! -f "$soundkit/Headers/NXTSound.h" ] ||
   [ ! -r "$sound_file" ]; then
    echo "A built SoundKit, its headers, and a readable sound file are required." >&2
    exit 2
fi

gnustep_config=${GNUSTEP_CONFIG:-gnustep-config}
if ! command -v "$gnustep_config" >/dev/null 2>&1; then
    echo "Set GNUSTEP_CONFIG to the path to gnustep-config." >&2
    exit 2
fi

build=$(mktemp -d "${TMPDIR:-/tmp}/soundkit-event-playback.XXXXXX")
trap 'rm -rf "$build"' EXIT
trap 'exit 1' HUP INT TERM

cat > "$build/probe.m" <<'OBJC'
#import <AppKit/AppKit.h>
#import "NXTSound.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void pumpRunLoop(double seconds)
{
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

int main(int argc, char **argv)
{
    (void)argc;
    @autoreleasepool {
        NSString *path = [[NSFileManager defaultManager]
            stringWithFileSystemRepresentation:argv[1] length:strlen(argv[1])];
        NXTSound *sound = [[NXTSound alloc] initWithContentsOfFile:path
                                                     byReference:YES
                                                      streamType:SNDEventType];
        if (sound == nil) {
            fputs("Could not initialize event sound. Check the file and NSSound plug-ins.\n", stderr);
            return 2;
        }

        BOOL passed = YES;
        for (int trial = 1; trial <= 3; trial++) {
            BOOL started = [sound play];
            BOOL playing = [sound isPlaying];
            pumpRunLoop([sound duration] + 0.25);
            BOOL playingAfterCompletion = [sound isPlaying];
            printf("play %d: accepted=%d playing=%d playing_after_completion=%d\n",
                   trial, started, playing, playingAfterCompletion);
            passed = passed && started && playing && !playingAfterCompletion;
        }

        [sound setLoops:YES];
        BOOL started = [sound play];
        // GNUstep's pause and stop use tryLock. Give an in-flight read time
        // to release the lock before treating a rejected request as a failure.
        BOOL paused = NO;
        for (int attempt = 0; started && !paused && attempt < 1000; attempt++) {
            paused = [sound pause];
            if (!paused) usleep(1000);
        }
        BOOL playingAfterPause = [sound isPlaying];
        BOOL resumed = paused && [sound resume];
        BOOL playingAfterResume = [sound isPlaying];
        BOOL stopped = NO;
        for (int attempt = 0; started && !stopped && attempt < 1000; attempt++) {
            stopped = [sound stop];
            if (!stopped) usleep(1000);
        }
        pumpRunLoop(0.25);
        printf("loop: accepted=%d paused=%d playing_after_pause=%d "
               "resumed=%d playing_after_resume=%d stopped=%d\n",
               started, paused, playingAfterPause, resumed, playingAfterResume, stopped);
        passed = passed && started && paused && !playingAfterPause &&
                 resumed && playingAfterResume && stopped;
        [sound release];
        puts(passed ? "\033[32mPASS\033[0m" : "\033[31mFAIL\033[0m");
        return passed ? 0 : 1;
    }
}
OBJC

objc_flags=$("$gnustep_config" --objc-flags)
gui_libs=$("$gnustep_config" --gui-libs)
# gnustep-config returns space-separated compiler and linker arguments.
${CC:-clang} $objc_flags -I"$soundkit/Headers" "$build/probe.m" \
    -L"$soundkit" -lSoundKit $gui_libs -o "$build/probe"

export LD_LIBRARY_PATH="$soundkit${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
"$build/probe" "$sound_file"