# Building libdispatch on FreeBSD

`Packaging/Sources/0_build_libdispatch.sh` uses the FreeBSD build helper to
compile the C libraries from swift-corelibs-libdispatch swift-5.10.1-RELEASE.
The helper checks the archive's SHA-256 and applies the C build patches from
the FreeBSD `lang/swift510` port at commit
`b83952c07f19c664b7b9eeae55aad54772efb5df`.

The helper installs libdispatch and BlocksRuntime under the NextSpace prefix.
The dispatch library uses ABI major 1 and version 1.3. The helper also
supports staged installation through its DESTDIR argument.
