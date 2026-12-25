#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Serves one rekordbox drive to every FM-1 plugged into this computer at once (they share a port name, so ports are
opened by number). Protocol and frames: fm1_drive.py, by Francisco Outon.   Ctrl-C stops.
  tools/fm1_two.py DRIVE               a rekordbox USB drive or a folder with PIONEER in it (macOS: an image is made)
  tools/fm1_two.py IMAGE FILES_DIR     a drive image, and the folder the tracks are in"""
import json, os, re, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "base", "tools")]
import rtmidi
from fm1_drive import HDR, b7, data_frame, find_file, hello, make_image, unpack7
from fm1ports import PORT_RE as USUAL
PORT_RE = re.compile(r"dj-?fm|" + USUAL.pattern, re.I)   # (a Mac may keep the name of the firmware before)
SR = [0x7D, 0x53, 0x52]
LIST = "import rtmidi;import re;print(len([n for n in rtmidi.MidiIn().get_ports() if re.search(%r,n,re.I)]))" % PORT_RE.pattern


def ours(m):
    return [i for i, n in enumerate(m.get_ports()) if PORT_RE.search(n)]


def count():                     # in a new process: a running one does not see units come and go
    try:
        return int(subprocess.run([sys.executable, "-c", LIST], capture_output=True, text=True, timeout=10).stdout)
    except Exception:
        return -1


class Files:                     # the open tracks, for all units (and kept when this restarts itself)
    def __init__(self, root, state):
        self.root, self.lock, self.next, self.open = root, threading.Lock(), 0, {}
        for h, p in state.items():
            self.add(int(h), p)
            self.next = int(h)

    def add(self, h, p):
        self.open[h] = (open(p, "rb"), threading.Lock(), p)

    def new(self, path):
        p = find_file(self.root, path)
        if not p:
            return 0, 0, None
        with self.lock:
            self.next = self.next % 127 + 1
            self.add(self.next, p)
            return self.next, os.path.getsize(p), p

    def read(self, h, off, n):
        f, lock, _ = self.open[h]
        with lock:
            f.seek(off)
            d = f.read(n)
        return d + bytes(n - len(d))


class Unit:
    def __init__(self, nr, inp, disk, files):
        self.nr, self.inp, self.out, self.disk, self.files = nr, inp, None, disk, files
        self.lock, self.cv, self.req = threading.Lock(), threading.Condition(), None
        self.audio = self.sent = 0
        self.answered = threading.Event()
        inp.ignore_types(sysex=False)
        inp.set_callback(self.heard)
        threading.Thread(target=self.audio_loop, daemon=True).start()

    def send(self, data):
        with self.lock:
            if self.out:
                self.out.send_message([0xF0] + list(data) + [0xF7])

    def heard(self, event, _=None):
        try:
            self.handle(list(event[0])[1:-1])
        except Exception as e:
            print("FM-1 #%d: a message failed: %r" % (self.nr, e))

    def handle(self, d):
        if d[:4] == SR + [1] and len(d) > 5:
            self.answered.set()
        elif d[:4] == HDR + [ord("O")] and len(d) > 5:
            threading.Thread(target=self.do_open, args=(d[4], unpack7(bytes(d[5:])).decode("utf-8", "replace")),
                             daemon=True).start()
        elif d[:4] == HDR + [ord("G")] and len(d) == 12:
            off = sum(v << (7 * k) for k, v in enumerate(d[6:11]))
            if d[5] in self.files.open:
                with self.cv:                # (one audio read at a time: a new one makes the last one moot)
                    self.req = (d[4], d[5], off, min(d[11], 16))
                    self.cv.notify()
        elif d[:4] == HDR + [ord("R")] and len(d) == 11:
            lba = sum(v << (7 * k) for k, v in enumerate(d[5:10]))
            for i in range(min(d[10], 16)):
                self.send(data_frame(d[4], i, self.disk(lba + i)))

    def do_open(self, tag, path):
        h, size, p = self.files.new(path)
        print("FM-1 #%d: %s" % (self.nr, "loading " + os.path.basename(p) if p else "track not found: " + path))
        self.send(HDR + [ord("S"), tag, h] + b7(size))

    def audio_loop(self):
        while True:
            with self.cv:
                while not self.req:
                    self.cv.wait()
                tag, h, off, n = self.req
                self.req = None
            data = self.files.read(h, off, 512 * n)
            for i in range(n):
                if self.req:
                    break
                self.send(data_frame(tag, i, data[512 * i:512 * i + 512]))
                self.audio += 512


def pair(units, outs):
    """which output belongs to which input: each output is asked in turn, and the unit that answers has it"""
    left = list(outs)
    for o in outs:
        for _ in range(3):
            for u in units:
                u.answered.clear()
            o.send_message([0xF0] + SR + [1, 1, 0xF7])
            end = time.time() + 0.5
            while time.time() < end and not any(u.answered.is_set() for u in units):
                time.sleep(0.01)
            hit = [u for u in units if u.answered.is_set()]
            if len(hit) == 1 and not hit[0].out:
                hit[0].out = o
                left.remove(o)
            if hit:
                break
    for u in units:                      # (no answer: in the order the computer lists them)
        if not u.out and left:
            u.out = left.pop(0)


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[1] in ("-h", "--help"):
        raise SystemExit(__doc__)
    img, root = sys.argv[1], sys.argv[-1]
    if os.path.isdir(img):
        img = make_image(root)
    f = open(img, "rb")
    blocks, dl = os.path.getsize(img) // 512, threading.Lock()

    def disk(lba):
        with dl:
            f.seek(lba * 512)
            s = f.read(512)
        return s + bytes(512 - len(s))
    files = Files(root, json.loads(os.environ.pop("FM1_TWO", "{}")))
    ins, outs = ours(rtmidi.MidiIn()), ours(rtmidi.MidiOut())
    units, ports = [], []
    for k, i in enumerate(ins):
        m = rtmidi.MidiIn()
        m.open_port(i)
        units.append(Unit(k + 1, m, disk, files))
    for i in outs:
        m = rtmidi.MidiOut()
        m.open_port(i)
        ports.append(m)
    pair(units, ports)
    print("Serving %d FM-1%s. Ctrl-C stops." % (len(units), "" if len(units) == 1 else "s")
          if units else "Waiting for an FM-1. MIDI devices here: " + (", ".join(rtmidi.MidiIn().get_ports()) or "none"))
    t = 0
    try:
        while True:
            for u in units:
                u.send(hello(blocks))
            time.sleep(1)
            t += 1
            if t % 3 == 0:
                n = count()
                if n >= 0 and n != len(ins):         # one came or went: open the ports again, tracks kept
                    time.sleep(1)
                    print("An FM-1 was plugged in, unplugged or restarted.")
                    os.environ["FM1_TWO"] = json.dumps({h: v[2] for h, v in files.open.items()})
                    for p in [u.inp for u in units] + ports:
                        p.close_port()
                    sys.stdout.flush()
                    os.execv(sys.executable, [sys.executable, "-u"] + sys.argv)
            if t % 10 == 0 and any(u.audio for u in units):
                print("Audio: " + ", ".join("#%d %d KB/s" % (u.nr, u.audio // 10240) for u in units))
                for u in units:
                    u.audio = 0
    except KeyboardInterrupt:
        for u in units:
            u.send(HDR + [ord("X")])
        time.sleep(0.2)
        print("\nStopped.")


if __name__ == "__main__":
    main()
