# SPDX-License-Identifier: GPL-3.0-only
"""One job at a time, started on the TV or in the browser. Both show its progress."""

from json import JSONDecodeError
from subprocess import CalledProcessError
from threading import Lock, Thread
from urllib.error import HTTPError, URLError
from zipfile import BadZipFile

from disks import RecoveryError


class Busy(RecoveryError):
	pass


class Job:
	number = 0

	def __init__(self, title, origin):
		Job.number += 1
		self.id, self.title, self.origin = Job.number, title, origin
		self.message, self.percent = "Please wait", None
		self.done, self.error, self.result = False, "", None

	def progress(self, message, percent=None):
		self.message, self.percent = message, percent

	def state(self):
		text = self.result if isinstance(self.result, str) else ""
		return {"id": self.id, "title": self.title, "origin": self.origin, "message": self.message, "percent": self.percent,
			"done": self.done, "error": self.error, "result": text}


def explain(error):
	if isinstance(error, HTTPError):
		return f"The server answers with error {error.code}."
	if isinstance(error, (URLError, TimeoutError, ConnectionError)):
		return f"The server cannot be reached ({getattr(error, 'reason', error)})."
	if isinstance(error, (BadZipFile, JSONDecodeError, EOFError)):
		return "The file is damaged."
	if isinstance(error, CalledProcessError):
		return f"{error.cmd[0]} failed."
	return str(error) or type(error).__name__


class Jobs:
	def __init__(self):
		self.lock = Lock()
		self.current = None  # stays after its end, the browser shows the result
		self.finished = None  # called after every job

	def busy(self):
		return bool(self.current and not self.current.done)

	def start(self, title, function, *args, origin="tv", **kwargs):
		with self.lock:
			if self.busy():
				raise Busy(f"Something else is running: {self.current.title}.")
			job = self.current = Job(title, origin)
		Thread(target=self.work, args=(job, function, args, kwargs), daemon=True).start()
		return job

	def work(self, job, function, args, kwargs):
		print(f"job {job.id} ({job.origin}): {job.title}", flush=True)
		try:
			job.result = function(*args, progress=job.progress, **kwargs)
		except Exception as error:  # noqa: BLE001 - shown on the screen
			job.error = explain(error)
			print(f"job {job.id} failed: {type(error).__name__}: {error}", flush=True)
		try:
			if self.finished:
				self.finished()
		except Exception as error:  # noqa: BLE001
			print(f"after job {job.id}: {type(error).__name__}: {error}", flush=True)
		job.done = True
