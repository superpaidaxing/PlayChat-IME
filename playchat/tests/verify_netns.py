"""Run inside a dedicated empty network namespace, retaining Wine's 32/64-bit Unix IPC."""
import errno
import socket
import subprocess
import sys

assert {name for _, name in socket.if_nameindex()} == {"lo"}, "Test has an external network interface"
for family, target in [(socket.AF_INET, ("8.8.8.8", 53)),
                       (socket.AF_INET6, ("2606:4700:4700::1111", 53))]:
    with socket.socket(family, socket.SOCK_STREAM) as channel:
        channel.settimeout(0.3)
        try:
            channel.connect(target)
        except OSError as error:
            assert error.errno in (errno.ENETUNREACH, errno.EAFNOSUPPORT, errno.EADDRNOTAVAIL), error
        else:
            raise AssertionError("Offline test unexpectedly reached an external address")
print("Verified isolated network namespace: only loopback, IPv4/IPv6 Internet routes unavailable", flush=True)
sys.exit(subprocess.run(sys.argv[1:]).returncode)
