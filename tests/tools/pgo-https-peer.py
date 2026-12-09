#!/usr/bin/env python3
"""The TLS file server of tests/tools/run-pgo-train.sh.

  pgo-https-peer.py PORT DIR

Serves DIR/www over TLS with DIR/cert.pem and DIR/key.pem, so that the guest's
`fetch https://...` moves a fixed amount of data through tls.library.

SPDX-License-Identifier: MIT
"""
import http.server
import os
import ssl
import sys

port, d = int(sys.argv[1]), sys.argv[2]
os.chdir(os.path.join(d, "www"))
server = http.server.ThreadingHTTPServer(("0.0.0.0", port),
                                         http.server.SimpleHTTPRequestHandler)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.minimum_version = ssl.TLSVersion.TLSv1_2
ctx.load_cert_chain(os.path.join(d, "cert.pem"), os.path.join(d, "key.pem"))
server.socket = ctx.wrap_socket(server.socket, server_side=True)
server.serve_forever()
