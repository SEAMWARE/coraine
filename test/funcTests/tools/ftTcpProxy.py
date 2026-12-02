#!/usr/bin/env python3
#
# FILE            ftTcpProxy.py
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# A TCP proxy a test can take a server away with: listens on --port, forwards each connection to
# --target host:port.
#
#   SIGUSR1  down: every connection closed, the port closed - a client finds nothing there (refused)
#   SIGUSR2  up:   the port open again
#   SIGHUP   pause: nothing forwarded - every write and read through the proxy held up, the connections open
#   SIGWINCH resume
#   SIGTERM  exit
#
# Writes "ready" to stdout once it listens.
#
import argparse
import asyncio
import signal
import sys


class Proxy:
    def __init__(self, port, host, targetPort):
        self.port       = port
        self.host       = host
        self.targetPort = targetPort
        self.server     = None
        self.writers    = set()
        self.flowing    = asyncio.Event()
        self.flowing.set()

    async def pipe(self, reader, writer):
        try:
            while True:
                data = await reader.read(65536)
                if not data:
                    break
                await self.flowing.wait()
                writer.write(data)
                await writer.drain()
        except (ConnectionError, asyncio.CancelledError):
            pass
        finally:
            writer.close()

    async def client(self, cReader, cWriter):
        try:
            sReader, sWriter = await asyncio.open_connection(self.host, self.targetPort)
        except OSError:
            cWriter.close()
            return

        self.writers.update((cWriter, sWriter))
        await asyncio.gather(self.pipe(cReader, sWriter), self.pipe(sReader, cWriter))
        self.writers.discard(cWriter)
        self.writers.discard(sWriter)

    async def up(self):
        if self.server is None:
            self.server = await asyncio.start_server(self.client, "127.0.0.1", self.port, reuse_address=True)

    async def down(self):
        if self.server is not None:
            self.server.close()
            self.server = None
        for w in list(self.writers):
            w.transport.abort()                     # a reset: the client sees the connection gone at once
        self.writers.clear()


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port",   type=int, required=True)
    ap.add_argument("--target", required=True)       # host:port
    args = ap.parse_args()

    host, port = args.target.rsplit(":", 1)
    proxy      = Proxy(args.port, host, int(port))
    loop       = asyncio.get_running_loop()
    stop       = asyncio.Event()

    loop.add_signal_handler(signal.SIGUSR1, lambda: asyncio.ensure_future(proxy.down()))
    loop.add_signal_handler(signal.SIGUSR2, lambda: asyncio.ensure_future(proxy.up()))
    loop.add_signal_handler(signal.SIGHUP,   proxy.flowing.clear)
    loop.add_signal_handler(signal.SIGWINCH, proxy.flowing.set)
    loop.add_signal_handler(signal.SIGTERM,  stop.set)

    await proxy.up()
    print("ready", flush=True)
    await stop.wait()
    await proxy.down()


if __name__ == "__main__":
    asyncio.run(main())
    sys.exit(0)
