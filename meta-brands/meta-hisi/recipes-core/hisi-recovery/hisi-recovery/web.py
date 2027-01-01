# SPDX-License-Identifier: GPL-3.0-only
"""The recovery in the browser. A PIN on the screens of the receiver opens it."""

from hmac import compare_digest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from json import dumps, loads
from os import O_CREAT, O_TRUNC, O_WRONLY, open as osOpen
from os.path import dirname, join
from secrets import randbelow, token_urlsafe
from threading import Lock, Thread
from time import monotonic, sleep
from urllib.parse import parse_qs, unquote, urlsplit

from config import SCREENS
from disks import ROOTS, SLOTS, RecoveryError
from slots import slotName

TRIES = 5
PAUSE = 30
UPLOAD_LIMIT = 1 << 30
PIN_FILE = "/run/hisi/pin"


class Access:
	"""After TRIES wrong attempts there is a new PIN and a pause, so trying all of them is hopeless."""

	def __init__(self):
		self.lock = Lock()
		self.sessions = set()
		self.until = 0.0
		self.renew()

	def renew(self):
		self.pin, self.wrong = f"{randbelow(10000):04d}", 0
		# for those who are here with SSH
		with open(osOpen(PIN_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0o600), "w") as sink:
			sink.write(self.pin + "\n")

	def login(self, pin):
		with self.lock:
			if monotonic() < self.until:
				raise RecoveryError("Too many attempts. Wait half a minute, then use the new PIN on the TV.")
			if not compare_digest(str(pin).encode(), self.pin.encode()):
				self.wrong += 1
				if self.wrong >= TRIES:
					self.renew()
					self.until = monotonic() + PAUSE
				raise RecoveryError(f"This is not the PIN {SCREENS}.")
			self.wrong = 0
			session = token_urlsafe(32)
			self.sessions.add(session)
			return session


class Handler(BaseHTTPRequestHandler):
	protocol_version = "HTTP/1.1"
	server_version, sys_version = "hisi-recovery", ""
	timeout = 60
	actions = access = page = None

	def log_message(self, *args):
		pass

	def reply(self, code, body, kind="application/json", headers=()):
		data = body if isinstance(body, bytes) else dumps(body).encode()
		self.send_response(code)
		for name, value in (("Content-Type", kind), ("Content-Length", str(len(data))), ("Cache-Control", "no-store"),
				("X-Content-Type-Options", "nosniff"), ("X-Frame-Options", "DENY"),
				("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; img-src data:"), *headers):
			self.send_header(name, value)
		self.end_headers()
		if self.command != "HEAD":
			self.wfile.write(data)

	def allowed(self):
		for item in (self.headers.get("Cookie") or "").split(";"):
			name, _, value = item.strip().partition("=")
			if name == "session" and value in self.access.sessions:
				return True
		return False

	def refuse(self, code, text):
		# the rest of the request is not read
		self.close_connection = True
		self.reply(code, {"error": text}, headers=(("Connection", "close"),))

	def do_GET(self):
		path = urlsplit(self.path).path
		if path == "/":
			self.reply(200, self.page, "text/html; charset=utf-8")
		elif path == "/api/state":
			if self.allowed():
				self.reply(200, self.actions.snapshot())
			else:
				self.reply(401, {"error": "login"})
		else:
			self.reply(404, {"error": "not found"})

	do_HEAD = do_GET

	def body(self):
		length = int(self.headers.get("Content-Length") or 0)
		if not 0 <= length <= 65536:
			raise RecoveryError("The request is too large.")
		content = loads(self.rfile.read(length) or b"{}")
		if not isinstance(content, dict):
			raise RecoveryError("The request is not valid.")
		return content

	def do_POST(self):
		url = urlsplit(self.path)
		# another web site cannot send this header, so it cannot use the session of the browser
		if self.headers.get("X-Recovery") != "1":
			self.refuse(403, "The request does not come from this page.")
			return
		try:
			if url.path == "/api/login":
				session = self.access.login(self.body().get("pin", ""))
				self.reply(200, {}, headers=(("Set-Cookie", f"session={session}; HttpOnly; SameSite=Strict; Path=/"),))
			elif not self.allowed():
				self.refuse(401, "login")
			elif url.path == "/api/upload":
				self.upload(unquote(parse_qs(url.query).get("name", ["image.zip"])[0]))
			elif url.path == "/api/job":
				self.job(self.body())
				self.reply(200, {})
			else:
				self.refuse(404, "not found")
		except (RecoveryError, ValueError) as error:
			self.refuse(400, str(error) if isinstance(error, RecoveryError) else "The request is not valid.")

	def upload(self, name):
		length = int(self.headers.get("Content-Length") or 0)
		if not 0 < length <= UPLOAD_LIMIT:
			raise RecoveryError("The file is too large or empty.")
		job = self.actions.jobs.start("Receive an image", self.actions.upload, self.rfile, length, name[:120], origin="browser")
		while not job.done:
			sleep(0.2)
		if job.error:
			self.refuse(400, job.error)
		else:
			self.reply(200, {})

	def job(self, content):
		actions, jobs = self.actions, self.actions.jobs
		kind = content.get("action")
		where = content.get("medium"), content.get("slot")
		if kind in ("install", "backup", "delete", "start") and (where[0] not in tuple(ROOTS) or type(where[1]) is not int or where[1] not in SLOTS):
			raise RecoveryError("There is no such slot.")
		if kind == "install":
			source = content.get("source")
			if not isinstance(source, dict):
				raise RecoveryError("Choose an image.")
			jobs.start(f"Install into {slotName(*where)}", actions.install, source, *where, boot=content.get("boot") is True, origin="browser")
		elif kind in ("backup", "backup-android"):
			device = content.get("device")
			if not any(x["device"] == device and x["writable"] for x in actions.state.get("storage", ())):
				raise RecoveryError("Choose a USB stick.")
			if kind == "backup":
				jobs.start(f"Back up {slotName(*where)}", actions.backup, *where, device, origin="browser")
			else:
				jobs.start("Back up Android", actions.backupAndroid, device, origin="browser")
		elif kind == "delete":
			jobs.start(f"Empty {slotName(*where)}", actions.delete, *where, origin="browser")
		elif kind == "card":
			jobs.start("Set up the SD card", actions.setUpCard, str(content.get("id") or ""), origin="browser")
		elif kind == "emmc":
			if content.get("erase") is not True:
				raise RecoveryError("Nothing was erased.")
			jobs.start("Set up the internal memory", actions.setUpEmmc, origin="browser")
		elif kind == "start":
			jobs.start("Restart", actions.startSlot, *where, origin="browser")
		elif kind == "android" and actions.state.get("android"):
			jobs.start("Android", actions.startAndroid, origin="browser")
		elif kind in ("restart", "off"):
			jobs.start("Switch off" if kind == "off" else "Restart", actions.power, kind == "off", origin="browser")
		elif kind == "online":
			jobs.start("Images on the server", actions.listOnline, origin="browser")
		elif kind == "refresh":
			jobs.start("Refresh", lambda progress: "", origin="browser")
		else:
			raise RecoveryError("The request is not valid.")


def serve(actions, access, port=80):
	with open(join(dirname(__file__), "index.html"), "rb") as source:
		page = source.read()
	handler = type("RecoveryHandler", (Handler,), {"actions": actions, "access": access, "page": page})
	server = ThreadingHTTPServer(("", port), handler)
	server.daemon_threads = True
	Thread(target=server.serve_forever, daemon=True).start()
	return server
