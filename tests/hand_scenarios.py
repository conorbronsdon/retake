"""End-to-end scenarios for note edits by hand, the lock, and the cache clean-up.

tests/e2e.py runs them. Each gets a `Copy` of the tool from there.
"""
import time
import json
import os
import subprocess


def check(cond, what):
    if not cond:
        raise AssertionError(what)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def song_json(c):
    return json.loads(read(c.path("song.json")))


def current(c):
    return int(read(c.path("takes/current")).strip())


def pattern(song, lane):
    """The first pattern of the lane that plays in the drop."""
    names = [p["name"] for p in song["patterns"] if p["lane"] == lane]
    name = next(n for n in names if n.startswith("drop"))
    return next(p for p in song["patterns"] if p["name"] == name)


def bass_note(c):
    p = pattern(song_json(c), "bass")
    return p["name"], p["notes"][0]


def hand(c, edits, code=0):
    """`retake hand`, as the window runs it."""
    file = c.path(".retake/hand.json")
    os.makedirs(os.path.dirname(file), exist_ok=True)
    with open(file, "w", encoding="utf-8", newline="") as f:
        json.dump({"edits": edits, "keep": []}, f)
    done = subprocess.run([c.cli, "hand", c.song, file],
                          capture_output=True, text=True, encoding="utf-8", env=c.env)
    out = done.stdout + done.stderr
    check(done.returncode == code, f"retake hand: exit {done.returncode}, expected {code}\n{out}")
    return out


def change(name, note, **new):
    """An edit of one note: what the window sends after a drag."""
    after = dict(note, hand=True)
    after.update(new)
    return {"pattern": name, "before": note, "after": {k: v for k, v in after.items() if v is not None}}


def note_text(c, note):
    """The exact text of the note object in song.json, which an undo puts back."""
    text = read(c.path("song.json")).decode()
    decoder = json.JSONDecoder()
    at = text.find('"at"')
    while at >= 0:
        start = text.rfind("{", 0, at)
        value, end = decoder.raw_decode(text, start)
        if value == note:
            return text[start:end]
        at = text.find('"at"', at + 1)
    raise AssertionError(f"no note {note}")


def hand_takes(c):
    """A hand edit makes a take that plays; its undo gives back the exact old take."""
    original = c.sources()
    name, note = bass_note(c)
    old_text = note_text(c, note)
    edit = change(name, note, pitch="G1")
    out = hand(c, [edit])
    check("take 2" in out, out)
    check(c.takes() == ["001", "002"] and current(c) == 2, (c.takes(), current(c)))
    for line in out.splitlines():
        if line.startswith("times "):
            print("      hand edit, ms:", line[6:])
    info = json.loads(read(c.path("takes/002/take.json")))
    check(info["hand"] is True and info["note"] == f"By hand: bass {note['pitch']} to G1", info)
    changed = [a for a, b in zip(read(c.path("song.json")).split(b"\n"), original["song.json"].split(b"\n")) if a != b]
    check(len(changed) == 1, changed)
    back = {"pattern": name, "before": edit["after"], "after": note, "restore": old_text}
    out = hand(c, [back])
    check("take 1" in out, out)
    check(c.sources() == original, "the undo did not give the exact old files")
    check(c.takes() == ["001", "002"] and current(c) == 1, (c.takes(), current(c)))
    # The undo rendered take 1 again, so the two can be compared.
    check(read(c.path("cache/001/bass.f32")) != read(c.path("cache/002/bass.f32")), "same bass")
    for lane in ["voice", "chords", "snare", "kick"]:
        check(read(c.path("cache/001", lane + ".f32")) == read(c.path("cache/002", lane + ".f32")), lane)

    # The same edit again is the same take.
    hand(c, [edit])
    check(c.takes() == ["001", "002"] and current(c) == 2, (c.takes(), current(c)))
    # A deleted note makes no sound and stays in the file, locked.
    after = song_json(c)
    edited = next(p for p in after["patterns"] if p["name"] == name)["notes"][0]
    hand(c, [change(name, edited, off=True)])
    gone = next(p for p in song_json(c)["patterns"] if p["name"] == name)["notes"][0]
    check(gone["off"] is True and gone["hand"] is True, gone)


def hand_mark(c, agent_changes_same_note):
    """An edit while an agent works on a mark; then check, offer and undo keep the edit."""
    name, note = bass_note(c)
    c.mark(22.9, 23.6, "snare", "snare too long here")
    c.next()
    c.retake("scope", "1", "sound", "Every snare is too long.")
    c.shorten_snare()
    instruments = read(c.path("instruments/drums.blood"))
    if agent_changes_same_note:
        song = read(c.path("song.json")).decode()
        old = note_text(c, note)
        with open(c.path("song.json"), "w", encoding="utf-8", newline="") as f:
            f.write(song.replace(old, old.replace(f'"{note["pitch"]}"', '"A1"'), 1))
    hand(c, [change(name, note, pitch="G1")])
    person = next(p for p in song_json(c)["patterns"] if p["name"] == name)["notes"][0]
    check(person["pitch"] == "G1" and person["hand"] is True, person)
    check(read(c.path("instruments/drums.blood")) == instruments, "the hand edit changed the agent's work")
    taken = current(c)
    check(taken == 2, taken)
    # The new take has the instruments of the old take, not the unfinished ones.
    snapshot = read(c.path("takes/002/instruments/drums.blood.snapshot"))
    check(snapshot == read(c.path("takes/001/instruments/drums.blood.snapshot")), "unfinished work in the take")
    claim = json.loads(read(c.path(".retake/claim.json")))
    check(claim["take"] == 2 and c.load("marks/001.json")["take"] == 2, claim)
    out = c.retake("check")
    check("All checks passed" in out, out)
    c.retake("offer", "1", "--summary", "Shorter snare tail")
    offered = current(c)
    check(offered > taken, offered)
    c.app("undo", 1)
    check(current(c) == taken, (current(c), taken))
    after = next(p for p in song_json(c)["patterns"] if p["name"] == name)["notes"][0]
    check(after == person, after)
    check(read(c.path("instruments/drums.blood")) != instruments, "the agent's change is still there")


def hand_keeps_late_save(c):
    """An agent saves song.json while `retake hand` renders: both changes stay."""
    name, note = bass_note(c)
    c.mark(22.9, 23.6, "snare", "snare too loud here")
    c.next()
    hand(c, [])
    song = read(c.path("song.json")).decode()
    snare = pattern(json.loads(song), "snare")["notes"][0]
    old = note_text(c, snare)
    late = song.replace(old, old[:-1] + ', "vowel": "a"}' if '"vowel"' not in old else old, 1)
    check(late != song, "the late save must change something")
    file = c.path(".retake/hand.json")
    with open(file, "w", encoding="utf-8", newline="") as f:
        json.dump({"edits": [change(name, note, pitch="G1")], "keep": []}, f)
    run = subprocess.Popen([c.cli, "hand", c.song, file],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", env=c.env)
    while run.poll() is None and not os.path.exists(c.path("cache/hand")):
        time.sleep(0.002)
    check(run.poll() is None, "the render ended before the late save")
    with open(c.path("song.json"), "w", encoding="utf-8", newline="") as f:
        f.write(late)
    out = run.communicate()[0]
    check(run.returncode == 0, out)
    now = read(c.path("song.json")).decode()
    check('"vowel": "a"' in now, "the late save is lost")
    check(next(p for p in json.loads(now)["patterns"] if p["name"] == name)["notes"][0]["pitch"] == "G1", "the hand edit is lost")


def hand_during_mark(c):
    hand_mark(c, False)


def hand_over_agent(c):
    hand_mark(c, True)


def locked(c):
    """An agent cannot change, move or delete a note that the person edited."""
    name, note = bass_note(c)
    hand(c, [change(name, note, pitch="G1")])
    c.mark(20.6, 21.0, "bass", "more weight here")
    got = c.next()
    check(any(e.get("locked") for e in got["events"]), got["events"][:3])
    good = read(c.path("song.json")).decode()
    person = next(p for p in json.loads(good)["patterns"] if p["name"] == name)["notes"][0]
    old = note_text(c, person)
    attempts = {
        "changed": old.replace('"G1"', '"A1"'),
        "moved": old.replace(f'"{person["at"]}"', '"1.1.3"'),
        "deleted": old.replace('"hand": true', '"hand": true, "off": true') if '"hand": true' in old
        else old[:-1] + ', "off": true}',
    }
    for what, text in attempts.items():
        check(text != old, what)
        with open(c.path("song.json"), "w", encoding="utf-8", newline="") as f:
            f.write(good.replace(old, text, 1))
        out = c.retake("check", code=1)
        check("FAIL  locked" in out and "retake ask" in out, what + "\n" + out)
        c.retake("offer", "1", "--summary", "x", code=1)
    with open(c.path("song.json"), "w", encoding="utf-8", newline="") as f:
        f.write(good)
    out = c.retake("check")
    check("ok    locked" in out or "All checks passed" in out, out)


def hand_cleanup(c):
    """Only renders of older hand takes go; four hand renders stay at most."""
    name, note = bass_note(c)
    first = change(name, note, pitch="G1")
    old_text = note_text(c, note)
    hand(c, [first])
    # Back to take 1, which gets a render and is not a hand take.
    hand(c, [{"pattern": name, "before": first["after"], "after": note, "restore": old_text}])
    now = note
    for pitch in ["A1", "Bb1", "C2", "D2", "E2", "F2"]:
        edit = change(name, now, pitch=pitch)
        hand(c, [edit])
        now = edit["after"]
    check(c.takes() == ["%03d" % n for n in range(1, 9)], c.takes())
    rendered = sorted(n for n in os.listdir(c.path("cache")) if os.path.exists(c.path("cache", n, "render.json")))
    check(rendered == ["001", "005", "006", "007", "008"], rendered)
    check(current(c) == 8, current(c))


def hand_group(c):
    """Several notes in one edit file: one take, and the undo gives back the exact old file."""
    original = c.sources()
    song = song_json(c)
    beats = song["beats_per_bar"]

    def later(at):
        bar, beat, six = [int(x) for x in at.split(".")]
        n = ((bar - 1) * beats + beat - 1) * 4 + six
        return f"{n // (beats * 4) + 1}.{n // 4 % beats + 1}.{n % 4 + 1}"

    def step(note):
        bar, beat, six = [int(x) for x in note["at"].split(".")]
        return ((bar - 1) * beats + beat - 1) * 4 + six - 1

    # The pattern with the most notes that all have room for one more sixteenth.
    rooms = [p for p in song["patterns"]
             if all(step(n) + 1 + n["len"] <= p["bars"] * beats * 4 for n in p["notes"])]
    chosen = max(rooms, key=lambda p: len(p["notes"]))
    notes = sorted(chosen["notes"], key=step, reverse=True)
    check(len(notes) >= 3, len(notes))
    texts = [note_text(c, n) for n in notes]
    edits = [change(chosen["name"], n, at=later(n["at"])) for n in notes]
    hand(c, edits)
    check(c.takes() == ["001", "002"] and current(c) == 2, (c.takes(), current(c)))
    info = json.loads(read(c.path("takes/002/take.json")))
    check(info["note"].endswith(f"and {len(notes) - 1} more"), info)
    now = next(p for p in song_json(c)["patterns"] if p["name"] == chosen["name"])["notes"]
    check([n["at"] for n in now] == [later(n["at"]) for n in chosen["notes"]], now)
    back = [{"pattern": e["pattern"], "before": e["after"], "after": e["before"], "restore": t}
            for e, t in zip(edits, texts)][::-1]
    hand(c, back)
    check(c.sources() == original and current(c) == 1, "the undo did not give the exact old files")


def hand_clips(c):
    """A moved and a trimmed clip: one take each, silence where the clip was, exact undo."""
    original = c.sources()
    song = song_json(c)
    bars = {p["name"]: p["bars"] for p in song["patterns"]}
    lane_of = {p["name"]: p["lane"] for p in song["patterns"]}

    def place(line):
        return {"pattern": line["pattern"], "bar": line["bar"], "skip": 0, "bars": bars[line["pattern"]] * line.get("times", 1)}

    # The longest clip of the kick loses its last bar.
    line = max((a for a in song["arrangement"] if lane_of[a["pattern"]] == "kick"), key=lambda a: place(a)["bars"])
    was = place(line)
    check(was["bars"] >= 2, was)
    now = dict(was, bars=was["bars"] - 1)

    def clips(edit):
        file = c.path(".retake/hand.json")
        os.makedirs(os.path.dirname(file), exist_ok=True)
        with open(file, "w", encoding="utf-8", newline="") as f:
            json.dump({"edits": [], "clips": [edit], "keep": []}, f)
        done = subprocess.run([c.cli, "hand", c.song, file], capture_output=True, text=True, encoding="utf-8", env=c.env)
        check(done.returncode == 0, done.stdout + done.stderr)

    text = original["song.json"].decode()
    at = text.index("[", text.index('"arrangement"'))
    _, end = json.JSONDecoder().raw_decode(text, at)
    clips({"removed": [was], "added": [now]})
    check(c.takes() == ["001", "002"] and current(c) == 2, (c.takes(), current(c)))
    info = json.loads(read(c.path("takes/002/take.json")))
    check(info["note"] == f"By hand: clip {was['pattern']} {was['bars']} to {now['bars']} bars", info)
    clips({"removed": [now], "added": [was], "restore": text[at:end]})
    check(c.sources() == original and current(c) == 1, "the undo did not give the exact old files")
    # The undo rendered take 1, so the two can be compared.
    # In the bar that went away no kick starts, and all other kicks are the same.
    first = was["bar"] + now["bars"]

    def kicks(take):
        events = json.loads(read(c.path(f"cache/{take}/events.json")))["events"]
        return [e["id"] for e in events if e["lane"] == "kick"]

    gone = [k for k in kicks("001") if int(k.split("@")[1].split(".")[0]) == first]
    check(gone and kicks("002") == [k for k in kicks("001") if k not in gone], gone)
    check(read(c.path("cache/001/snare.f32")) == read(c.path("cache/002/snare.f32")), "the snare changed")


def hand_incremental(c):
    """Cold and warm hand renders agree byte for byte with a clean render."""
    name, note = bass_note(c)
    hand(c, [change(name, note, pitch="G1")])
    check(os.path.isfile(c.path("cache/002/voice.reuse")), "missing hand metadata")
    # Same-size damage and a missing stem must both trigger synthesis.
    with open(c.path("cache/002/voice.f32"), "r+b") as f:
        f.write(b"oops")
    os.remove(c.path("cache/002/kick.f32"))
    name, note = bass_note(c)
    hand(c, [change(name, note, pitch="A1")])
    warm = c.path("cache/003")
    clean = c.path("cache/clean")
    work = os.path.join(c.root, "build", "work")
    exe = "render.exe" if os.name == "nt" else "render"
    programs = [os.path.join(work, d, exe) for d in os.listdir(work)
                if os.path.isfile(os.path.join(work, d, exe))]
    check(len(programs) == 1, programs)
    subprocess.run([programs[0], c.song, clean], env=c.env, check=True, timeout=120)
    for filename in os.listdir(clean):
        check(read(os.path.join(clean, filename)) == read(os.path.join(warm, filename)),
              "incremental output differs from clean render for " + filename)


SCENARIOS = {"hand_incremental": hand_incremental, "hand_clips": hand_clips, "hand_group": hand_group, "hand_takes": hand_takes, "hand_during_mark": hand_during_mark, "hand_keeps_late_save": hand_keeps_late_save,
             "hand_over_agent": hand_over_agent, "locked": locked, "hand_cleanup": hand_cleanup}
