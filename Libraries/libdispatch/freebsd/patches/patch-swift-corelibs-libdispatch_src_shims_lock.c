--- swift-corelibs-libdispatch/src/shims/lock.c.orig	2023-06-15 00:55:45 UTC
+++ swift-corelibs-libdispatch/src/shims/lock.c
@@ -19,6 +19,10 @@
  */
 
 #include "internal.h"
+#if defined(__FreeBSD__)
+#include <sys/types.h>
+#include <sys/umtx.h>
+#endif
 
 #if TARGET_OS_MAC
 dispatch_static_assert(DLOCK_LOCK_DATA_CONTENTION ==
@@ -516,6 +520,27 @@
 			? INFINITE : ((nsecs + 1000000) / 1000000);
 	if (dwMilliseconds == 0) return ETIMEDOUT;
 	return WaitOnAddress(address, &value, sizeof(value), dwMilliseconds) == TRUE;
+#elif defined(__FreeBSD__)
+	(void)flags;
+	if (nsecs == DISPATCH_TIME_FOREVER) {
+		_umtx_op(address, UMTX_OP_WAIT_UINT, value, NULL, NULL);
+		return 0;
+	} else {
+		struct timespec tstimeout;
+		tstimeout.tv_sec = nsecs / NSEC_PER_SEC;
+		tstimeout.tv_nsec = (long)(nsecs % NSEC_PER_SEC);
+
+		int r = _umtx_op(address, UMTX_OP_WAIT_UINT, value, (void *)(uintptr_t)sizeof(struct timespec), &tstimeout);
+		if (r == -1) {
+			if (errno == ETIMEDOUT) {
+				return ETIMEDOUT;
+			} else {
+				return 0;
+			}
+		} else {
+			return 0;
+		}
+	}
 #else
 #error _dispatch_wait_on_address unimplemented for this platform
 #endif
@@ -530,6 +555,8 @@
 	_dispatch_futex_wake((uint32_t *)address, INT_MAX, FUTEX_PRIVATE_FLAG);
 #elif defined(_WIN32)
 	WakeByAddressAll((uint32_t *)address);
+#elif defined(__FreeBSD__)
+	_umtx_op((uint32_t *)address, UMTX_OP_WAKE, INT_MAX, NULL, NULL);
 #else
 	(void)address;
 #endif
@@ -614,6 +641,32 @@
 	(void)flags;
 	_dispatch_futex_lock_pi(&dul->dul_lock, NULL, 1, FUTEX_PRIVATE_FLAG);
 }
+#elif defined(__FreeBSD__)
+void
+_dispatch_unfair_lock_lock_slow(dispatch_unfair_lock_t dul,
+		dispatch_lock_options_t flags)
+{
+	dispatch_lock self = _dispatch_lock_value_for_self();
+	dispatch_lock old_value, new_value;
+
+	(void)flags;
+	for (;;) {
+		os_atomic_rmw_loop(&dul->dul_lock, old_value, new_value, acquire, {
+			if (likely(!_dispatch_lock_is_locked(old_value))) {
+				new_value = self;
+			} else {
+				new_value = old_value | DLOCK_WAITERS_BIT;
+				if (new_value == old_value) os_atomic_rmw_loop_give_up(break);
+			}
+		});
+		if (new_value == self) return;
+		if (unlikely(_dispatch_lock_is_locked_by(old_value, self))) {
+			DISPATCH_CLIENT_CRASH(0, "trying to lock recursively");
+		}
+		_dispatch_wait_on_address(&dul->dul_lock, new_value,
+				DISPATCH_TIME_FOREVER, 0);
+	}
+}
 #else
 void
 _dispatch_unfair_lock_lock_slow(dispatch_unfair_lock_t dul,
@@ -646,6 +699,10 @@
 #elif HAVE_FUTEX
 	// futex_unlock_pi() handles both OWNER_DIED which we abuse & WAITERS
 	_dispatch_futex_unlock_pi(&dul->dul_lock, FUTEX_PRIVATE_FLAG);
+#elif defined(__FreeBSD__)
+	if (_dispatch_lock_has_waiters(cur)) {
+		_dispatch_wake_by_address(&dul->dul_lock);
+	}
 #else
 	(void)dul;
 #endif
@@ -661,11 +718,16 @@
 #if HAVE_UL_UNFAIR_LOCK || HAVE_FUTEX
 	dispatch_lock *lock = &dgo->dgo_gate.dgl_lock;
 #endif
+#if !defined(__FreeBSD__)
 	uint32_t timeout = 1;
+#endif
 
 	for (;;) {
 		os_atomic_rmw_loop(&dgo->dgo_once, old_v, new_v, relaxed, {
 			if (likely(old_v == DLOCK_ONCE_DONE)) {
+#if defined(__FreeBSD__)
+				os_atomic_thread_fence(acquire);
+#endif
 				os_atomic_rmw_loop_give_up(return);
 			}
 #if DISPATCH_ONCE_USE_QUIESCENT_COUNTER
@@ -688,10 +750,15 @@
 #elif HAVE_FUTEX
 		_dispatch_futex_wait(lock, (dispatch_lock)new_v, NULL,
 				FUTEX_PRIVATE_FLAG);
+#elif defined(__FreeBSD__)
+		// Compare the full pointer-sized once state, including on big-endian hosts.
+		_umtx_op(&dgo->dgo_once, UMTX_OP_WAIT, new_v, NULL, NULL);
 #else
 		_dispatch_thread_switch(new_v, 0, timeout++);
 #endif
+#if !defined(__FreeBSD__)
 		(void)timeout;
+#endif
 	}
 }
 
@@ -706,6 +773,8 @@
 	_dispatch_unfair_lock_wake(&dgl->dgl_lock, ULF_WAKE_ALL);
 #elif HAVE_FUTEX
 	_dispatch_futex_wake(&dgl->dgl_lock, INT_MAX, FUTEX_PRIVATE_FLAG);
+#elif defined(__FreeBSD__)
+	_dispatch_wake_by_address(&dgl->dgl_lock);
 #else
 	(void)dgl;
 #endif
