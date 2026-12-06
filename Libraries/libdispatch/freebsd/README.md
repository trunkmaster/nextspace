# FreeBSD dispatch runtime

`build.sh` builds swift-corelibs-libdispatch swift-5.10.1-RELEASE with the
FreeBSD ports `lang/swift510/files/patch-swift-corelibs-libdispatch_*` patches
from ports commit `b83952c07f19c664b7b9eeae55aad54772efb5df`.
The release archive SHA256 is checked before extraction. Upstream source licensing is in the release archive.

Two imported patches have local changes:

- `event_kevent.c` compiles the workloop action labels only when both kevent
  workloops and workloop debugging are enabled, matching their callers.
  FreeBSD uses kqueue without Darwin workloops.
- `lock.c` supplies explicit FreeBSD slow paths. FreeBSD has neither Darwin
  unfair-lock support nor Linux futexes. The ports patch disabled the
  upstream thread-switch calls, so both FreeBSD contention loops polled with
  no backoff. The unfair lock now sets the waiter bit before waiting on its
  32-bit lock word with `UMTX_OP_WAIT_UINT`. The once gate waits on the full
  pointer-sized state with `UMTX_OP_WAIT` and acquires the completed state
  before returning. Unlock and once broadcast publish the new state before
  waking with `UMTX_OP_WAKE`. The wait operations compare their expected
  values in the kernel, so a release or completion racing a wait does not
  lose the wakeup. The FreeBSD installer alone applies these patches.

The unpatched 5.9.2 stage failed to compile FreeBSD lock primitives, but its
unchecked build/install commands continued. No installer dispatch library
was installed, so consumers silently linked the packaged libdispatch 6.1.1.
That runtime failed the GNUstep main-queue callback smoke test (0/1), while
this source with the ports patches passed (1/1) and restored WM interaction.

CMake installs dispatch with public ABI major 1 (project VERSION 1.3), so
existing FreeBSD consumers requesting libdispatch.so.1 and newly linked
consumers both select the same prefix library. Package-owned files under
/usr/local/lib are preserved. Session startup must put /usr/local/NextSpace/lib
first in LD_LIBRARY_PATH; verify actual process mappings.

The Linux stage is unchanged. The FreeBSD helper stops on all build/install
failures and supports DESTDIR through its third argument. Its fourth argument
is the install prefix, passed from Packaging/environment.sh as NEXTSPACE_PREFIX
(default /usr/local/NextSpace). It avoids the old postinstall that moved an
unversioned symlink as if it were a regular library.

Acceptance requires NSRunLoop callback execution and actual window/input
handling, not merely a quiet CPU or a desktop screenshot. See the harness
`wm-responsive.c` and `responsive-session-check.sh`. A host cold boot remains
a separate acceptance gate from repeated full Xorg session starts.
