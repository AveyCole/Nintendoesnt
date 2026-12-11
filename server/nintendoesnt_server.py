#!/usr/bin/env python3
"""
Nintendoesn't Online Lobby & Bridgeless BBA UDP Relay Server
------------------------------------------------------------
Zero external dependencies (Python 3.8+ standard library only).

Runs TWO lightweight services in one process:
  1. UDP BBA LAN Relay (default UDP :44777)
     Tunnels GameCube Broadband Adapter UDP packets (Mario Kart: Double Dash!!,
     Kirby Air Ride, 1080 Avalanche) between real Wiis running Nintendoesn't
     over the internet using 4-letter Room Codes and virtual 10.13.37.x LAN IPs.
  2. HTTP Lobby API (default TCP :44778)
     Powers the built-in OG Wii Room Browser inside Nintendoesn't Cover Flow.

Usage:
  python nintendoesnt_server.py --udp-port 44777 --http-port 44778
  python nintendoesnt_server.py --self-test
"""

import argparse
import http.server
import os
import socket
import socketserver
import struct
import sys
import threading
import time
import urllib.parse

NDNT_MAGIC = b"NDNT"
HDR_FMT = "!4s4sIIHH"
HDR_SIZE = struct.calcsize(HDR_FMT)  # 20 bytes

PEER_TTL_SEC = 90.0
ROOM_TTL_SEC = 600.0


def _vip(v: int) -> str:
    return socket.inet_ntoa(struct.pack("!I", v))


class RelayState:
    def __init__(self, udp_port: int, verbose: bool = False):
        self.lock = threading.Lock()
        self.verbose = verbose
        self.udp_port = udp_port
        # rooms[code] = { "code", "game_id", "game_name", "host", "max_players", "slots": {vip: nick}, "updated": ts }
        self.rooms = {}
        # peers[(room_code, vip, gc_port)] = { "addr": (ip, port), "seen": ts }
        self.peers = {}
        self.pkt_count = 0
        self.started_at = time.time()

    def prune(self):
        now = time.time()
        dead_peers = [k for k, v in self.peers.items() if now - v["seen"] > PEER_TTL_SEC]
        for k in dead_peers:
            del self.peers[k]
        dead_rooms = [c for c, r in self.rooms.items() if now - r["updated"] > ROOM_TTL_SEC]
        for c in dead_rooms:
            del self.rooms[c]

    def create_room(self, code: str, game_id: str, game_name: str, host: str):
        code = "".join(ch for ch in code.upper() if ch.isalnum())[:4].ljust(4, "X")
        with self.lock:
            self.prune()
            self.rooms[code] = {
                "code": code,
                "game_id": (game_id or "GM4E01")[:6].upper(),
                "game_name": (game_name or "BBA LAN Game")[:38].replace("|", " "),
                "host": (host or "WIIHOST")[:16].replace("|", " "),
                "max_players": 4,
                "slots": {1: host or "WIIHOST"},
                "updated": time.time(),
            }
            return code, 1, self.udp_port

    def join_room(self, code: str, nick: str):
        code = "".join(ch for ch in code.upper() if ch.isalnum())[:4].ljust(4, "X")
        with self.lock:
            self.prune()
            rm = self.rooms.get(code)
            if not rm:
                # Allow ad-hoc room joins even if host launched directly
                rm = {
                    "code": code,
                    "game_id": "GM4E01",
                    "game_name": f"Room {code}",
                    "host": nick or "WIIHOST",
                    "max_players": 4,
                    "slots": {1: "HOST"},
                    "updated": time.time(),
                }
                self.rooms[code] = rm
            nick = nick or "WIIPLAYER"
            # Re-joining with the same nickname keeps the same slot (same virtual IP)
            for s_no, s_nick in rm["slots"].items():
                if s_no != 1 and s_nick == nick:
                    rm["updated"] = time.time()
                    return code, s_no, self.udp_port
            slot = 2
            while slot in rm["slots"] and slot < 8:
                slot += 1
            rm["slots"][slot] = nick
            rm["updated"] = time.time()
            return code, slot, self.udp_port

    def list_rooms_text(self) -> str:
        with self.lock:
            self.prune()
            lines = []
            for code, r in sorted(self.rooms.items()):
                # Count live UDP VIPs or lobby slots
                live_vips = {vip for (rc, vip, _p) in self.peers.keys() if rc == code}
                pcnt = max(len(r["slots"]), len(live_vips), 1)
                lines.append(
                    f"ROOM|{code}|{r['game_id']}|{r['game_name']}|{r['host']}|{pcnt}|{r['max_players']}"
                )
            return "\n".join(lines) + ("\n" if lines else "")

    def handle_udp_packet(self, sock: socket.socket, data: bytes, addr):
        if len(data) < HDR_SIZE:
            return
        magic, room_b, src_vip, dst_vip, src_port, dst_port = struct.unpack(HDR_FMT, data[:HDR_SIZE])
        if magic != NDNT_MAGIC:
            return
        room = room_b.decode("ascii", errors="replace").upper()
        now = time.time()

        targets = []
        is_new = False
        with self.lock:
            is_new = (room, src_vip, src_port) not in self.peers
            self.pkt_count += 1
            # Register sender's NAT endpoint for this GC port
            self.peers[(room, src_vip, src_port)] = {"addr": addr, "seen": now}
            if room in self.rooms:
                self.rooms[room]["updated"] = now

            if dst_vip == 0:
                # HELLO / NAT registration packet only: nothing to forward
                pass
            elif dst_vip == 0xFFFFFFFF:
                # Broadcast (e.g. SSDP port 1900 discovery) -> fan out to every OTHER VIP in this room
                other_vips = {vip for (rc, vip, _p) in self.peers.keys() if rc == room and vip != src_vip}
                for ovip in other_vips:
                    ent = self.peers.get((room, ovip, dst_port))
                    if not ent:
                        # Fallback: deliver to any active port registered by that peer
                        for (rc, vip, _p), v in self.peers.items():
                            if rc == room and vip == ovip:
                                ent = v
                                break
                    if ent and (now - ent["seen"] <= PEER_TTL_SEC):
                        targets.append(ent["addr"])
            else:
                # Direct unicast to dst_vip:dst_port
                ent = self.peers.get((room, dst_vip, dst_port))
                if not ent:
                    for (rc, vip, _p), v in self.peers.items():
                        if rc == room and vip == dst_vip:
                            ent = v
                            break
                if ent and (now - ent["seen"] <= PEER_TTL_SEC):
                    targets.append(ent["addr"])

        if self.verbose or is_new:
            kind = "HELLO" if dst_vip == 0 else ("BCAST" if dst_vip == 0xFFFFFFFF else "UNICAST")
            print(f"[UDP] {room} {kind:7s} {_vip(src_vip)}:{src_port} -> "
                  f"{_vip(dst_vip) if dst_vip not in (0, 0xFFFFFFFF) else '*'}:{dst_port} "
                  f"{len(data) - HDR_SIZE}B from {addr[0]}:{addr[1]} -> {len(targets)} peer(s)"
                  + ("  [new peer]" if is_new else ""), flush=True)
        for taddr in targets:
            try:
                sock.sendto(data, taddr)
            except OSError:
                pass


def open_udp_socket(host: str, udp_port: int) -> socket.socket:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((host, udp_port))
    sock.settimeout(0.5)
    return sock


def run_udp_relay(state: RelayState, host: str, udp_port: int, stop_evt: threading.Event, sock=None):
    if sock is None:
        sock = open_udp_socket(host, udp_port)
    print(f"[UDP Relay] Listening on {host}:{udp_port}", flush=True)
    try:
        while not stop_evt.is_set():
            try:
                data, addr = sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                break
            state.handle_udp_packet(sock, data, addr)
    finally:
        sock.close()


def make_http_handler(state: RelayState):
    class LobbyHandler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            sys.stdout.write(f"[HTTP] {self.address_string()} - {fmt % args}\n")
            sys.stdout.flush()

        def _send_text(self, code: int, body: str, ctype: str = "text/plain; charset=utf-8"):
            raw = body.encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(raw)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(raw)

        def do_GET(self):
            parsed = urllib.parse.urlsplit(self.path)
            qs = urllib.parse.parse_qs(parsed.query)

            if parsed.path == "/api/rooms":
                self._send_text(200, state.list_rooms_text())
            elif parsed.path == "/api/create":
                code = qs.get("code", ["KART"])[0]
                game = qs.get("game", ["GM4E01"])[0]
                name = qs.get("name", ["BBA Game"])[0]
                host = qs.get("host", ["WIIPLAYER"])[0]
                rc, slot, uport = state.create_room(code, game, name, host)
                self._send_text(200, f"OK|{rc}|{slot}|{uport}\n")
            elif parsed.path == "/api/join":
                code = qs.get("code", ["KART"])[0]
                nick = qs.get("nick", ["WIIPLAYER"])[0]
                rc, slot, uport = state.join_room(code, nick)
                self._send_text(200, f"OK|{rc}|{slot}|{uport}\n")
            elif parsed.path == "/" or parsed.path == "/status":
                with state.lock:
                    state.prune()
                    rcnt = len(state.rooms)
                    pcnt = len(state.peers)
                    pkts = state.pkt_count
                    up = int(time.time() - state.started_at)
                body = (
                    f"Nintendoesn't Online Lobby & BBA UDP Relay\n"
                    f"Uptime: {up}s | Active Rooms: {rcnt} | Active Sockets: {pcnt} | Relayed Packets: {pkts}\n"
                    f"UDP Relay Port: {state.udp_port}\n\n"
                    f"{state.list_rooms_text()}"
                )
                self._send_text(200, body)
            else:
                self._send_text(404, "Not Found\n")

    return LobbyHandler


class ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    # On Windows SO_REUSEADDR lets a second copy share the port silently; only use it elsewhere
    allow_reuse_address = os.name != "nt"


def run_self_test() -> int:
    print("[Self-Test] Starting loopback Relay & Lobby verification...")
    state = RelayState(udp_port=44797)
    stop_evt = threading.Event()

    udp_thr = threading.Thread(target=run_udp_relay, args=(state, "127.0.0.1", 44797, stop_evt), daemon=True)
    udp_thr.start()
    httpd = ThreadedHTTPServer(("127.0.0.1", 44798), make_http_handler(state))
    http_thr = threading.Thread(target=httpd.serve_forever, daemon=True)
    http_thr.start()
    time.sleep(0.2)

    try:
        import urllib.request
        r1 = urllib.request.urlopen("http://127.0.0.1:44798/api/create?code=KART&game=GM4E01&name=Double%20Dash&host=WII1").read().decode()
        assert r1.startswith("OK|KART|1|44797"), f"Unexpected create reply: {r1}"
        r2 = urllib.request.urlopen("http://127.0.0.1:44798/api/join?code=KART&nick=WII2").read().decode()
        assert r2.startswith("OK|KART|2|44797"), f"Unexpected join reply: {r2}"
        r3 = urllib.request.urlopen("http://127.0.0.1:44798/api/join?code=KART&nick=WII2").read().decode()
        assert r3.startswith("OK|KART|2|44797"), f"Re-join should keep slot 2: {r3}"
        rooms = urllib.request.urlopen("http://127.0.0.1:44798/api/rooms").read().decode()
        assert "ROOM|KART|GM4E01|Double Dash|WII1|2|4" in rooms, f"Unexpected rooms reply: {rooms}"

        # Simulate two Wiis on 10.13.37.1 and 10.13.37.2 behind separate NAT ports
        wii1 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        wii2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        wii1.settimeout(2.0)
        wii2.settimeout(2.0)
        relay = ("127.0.0.1", 44797)
        vip1 = 0x0A0D2501
        vip2 = 0x0A0D2502

        # Both Wiis bind port 1900 and send HELLO
        wii1.sendto(struct.pack(HDR_FMT, NDNT_MAGIC, b"KART", vip1, 0, 1900, 0), relay)
        wii2.sendto(struct.pack(HDR_FMT, NDNT_MAGIC, b"KART", vip2, 0, 1900, 0), relay)
        time.sleep(0.05)

        # Wii 1 broadcasts SSDP discovery on port 1900 -> Wii 2 must receive it with src_vip=10.13.37.1!
        ssdp_payload = b"M-SEARCH * HTTP/1.1\r\nST: urn:nintendo-mkdd\r\n"
        wii1.sendto(struct.pack(HDR_FMT, NDNT_MAGIC, b"KART", vip1, 0xFFFFFFFF, 1900, 1900) + ssdp_payload, relay)
        pkt, _ = wii2.recvfrom(2048)
        m, rc, sv, dv, sp, dp = struct.unpack(HDR_FMT, pkt[:HDR_SIZE])
        assert (m, rc, sv, sp, dp, pkt[HDR_SIZE:]) == (NDNT_MAGIC, b"KART", vip1, 1900, 1900, ssdp_payload)

        # Wii 2 replies unicast directly to 10.13.37.1:1900 -> Wii 1 must receive it!
        reply_payload = b"HTTP/1.1 200 OK\r\nUSN: wii2-mkdd\r\n"
        wii2.sendto(struct.pack(HDR_FMT, NDNT_MAGIC, b"KART", vip2, vip1, 1900, 1900) + reply_payload, relay)
        pkt2, _ = wii1.recvfrom(2048)
        m2, rc2, sv2, dv2, sp2, dp2 = struct.unpack(HDR_FMT, pkt2[:HDR_SIZE])
        assert (m2, rc2, sv2, dv2, sp2, dp2, pkt2[HDR_SIZE:]) == (NDNT_MAGIC, b"KART", vip2, vip1, 1900, 1900, reply_payload)

        wii1.close()
        wii2.close()
        print("[Self-Test] PASS: HTTP Lobby + UDP Broadcast Discovery + Unicast Relay verified 100%!")
        return 0
    finally:
        stop_evt.set()
        httpd.shutdown()
        httpd.server_close()


VERSION = "3.1.0"
FROZEN = getattr(sys, "frozen", False)  # True when running as the packaged .exe


def lan_ips():
    """Best guess at this machine's LAN IPv4 addresses (no packets are sent)."""
    ips = []
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("192.0.2.1", 9))  # TEST-NET address: only picks the outbound interface
        ips.append(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            if ip not in ips and not ip.startswith(("127.", "169.254.")):
                ips.append(ip)
    except OSError:
        pass
    return ips


def pause_if_double_clicked():
    if FROZEN:
        try:
            input("\nPress Enter to close this window...")
        except EOFError:
            pass


def print_banner(http_port: int, udp_port: int):
    if os.name == "nt":
        os.system(f"title Nintendoesn't Relay Server {VERSION}")
    ips = lan_ips()
    main_ip = ips[0] if ips else "<this PC's IP>"
    bar = "=" * 62
    print(bar)
    print(f"  Nintendoesn't Online Relay Server  v{VERSION}")
    print(bar)
    print("  Server is running. Leave this window open while you play.")
    print()
    print("  On each Wii, open Nintendoesn't > Online > Relay Server")
    print(f"  and enter:   {main_ip}")
    print()
    print("  Playing with friends outside your home? Forward these ports")
    print(f"  on your router to this PC:  UDP {udp_port} and TCP {http_port},")
    print("  then give them your public IP instead.")
    print()
    print(f"  Status page:  http://{main_ip}:{http_port}/status")
    print("  Close this window (or press Ctrl+C) to stop the server.")
    print(bar, flush=True)


def main():
    ap = argparse.ArgumentParser(description="Nintendoesn't Online Lobby & BBA UDP Relay Server")
    ap.add_argument("--host", default="0.0.0.0", help="Bind address (default 0.0.0.0)")
    ap.add_argument("--udp-port", type=int, default=44777, help="UDP BBA Relay port (default 44777)")
    ap.add_argument("--http-port", type=int, default=44778, help="HTTP Lobby API port (default 44778)")
    ap.add_argument("--self-test", action="store_true", help="Run automated loopback test and exit")
    ap.add_argument("--verbose", "-v", action="store_true", help="Log every relayed packet (new peers are always logged)")
    args = ap.parse_args()

    if args.self_test:
        sys.exit(run_self_test())

    state = RelayState(udp_port=args.udp_port, verbose=args.verbose)
    stop_evt = threading.Event()
    try:
        udp_sock = open_udp_socket(args.host, args.udp_port)
        httpd = ThreadedHTTPServer((args.host, args.http_port), make_http_handler(state))
    except OSError as e:
        print(f"Could not start the server: {e}")
        print(f"Is another copy already running? Ports UDP {args.udp_port} / TCP {args.http_port} must be free.")
        pause_if_double_clicked()
        sys.exit(1)

    print_banner(args.http_port, args.udp_port)
    udp_thr = threading.Thread(target=run_udp_relay, args=(state, args.host, args.udp_port, stop_evt, udp_sock), daemon=True)
    udp_thr.start()
    print(f"[HTTP Lobby] Listening on http://{args.host}:{args.http_port}", flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down...")
    finally:
        stop_evt.set()
        httpd.shutdown()
        httpd.server_close()


if __name__ == "__main__":
    main()
