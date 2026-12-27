const $ = (q, el = document) => el.querySelector(q);
const all = (q, el = document) => [...el.querySelectorAll(q)];

// ---- copy ----
const INSTALL = {
  agent: "Install Retake from https://github.com/nodetool-ai/retake and open it.",
  shell: "curl -fsSL https://nodetool-ai.github.io/retake/install.sh | sh",
  power: "irm https://nodetool-ai.github.io/retake/install.ps1 | iex",
};
for (const button of all(".copy")) {
  button.addEventListener("click", async () => {
    const code = $("code", button.parentElement);
    try {
      await navigator.clipboard.writeText(code.textContent);
      button.textContent = "Copied";
    } catch {
      getSelection().selectAllChildren(code);
      button.textContent = "Press ⌘C";
    }
    setTimeout(() => (button.textContent = "Copy"), 1800);
  });
}
for (const way of all("[data-way]")) {
  way.addEventListener("click", () => {
    for (const other of all("[data-way]")) other.setAttribute("aria-pressed", other === way);
    const [before, url, after] = INSTALL[way.dataset.way].split(/(https:\S+)/);
    const link = Object.assign(document.createElement("span"), { className: "nb", textContent: url });
    $("[data-copybox] code").replaceChildren(before, link, after);
  });
}

// ---- the hero mark goes through the states of a real one: waits, in work, done ----
const hero = $("#heromark");
if (!matchMedia("(prefers-reduced-motion: reduce)").matches) {
  const sign = $(".badge", hero);
  sign.textContent = "1";
  setTimeout(() => { sign.textContent = "…"; hero.classList.add("working"); }, 1500);
  setTimeout(() => { sign.textContent = "✓"; hero.classList.remove("working"); }, 5100);
}

// ---- the demo: four loops run in step, and only their loudness changes ----
const LOOP = 6.857142857; // four bars at 140 BPM
const LEAD = 0.5;         // the files start this much before the first bar
const TEXT = {
  now: "Clearer “how low we can go go”: no overlap, longer vowels, natural mouth.",
  before: "The take before the mark: the words overlap and the vowels are cut.",
};
const demo = $("#demo"), head = $("#head"), status = $("#status");
let audio, gains, started = 0, take = "now", alone = false, loading = false;

const playing = () => audio?.state === "running" && demo.classList.contains("playing");

function mix() {
  if (!gains) return;
  const wanted = `${take === "now" ? "010" : "009"}-${alone ? "voice" : "mix"}`;
  for (const [name, gain] of Object.entries(gains)) gain.gain.setTargetAtTime(name === wanted ? 1 : 0, audio.currentTime, 0.012);
}

async function load() {
  audio = new AudioContext();
  const buffers = await Promise.all(["009-mix", "010-mix", "009-voice", "010-voice"].map(async (name) => {
    const file = await fetch(`audio/${name}.m4a`);
    if (!file.ok) throw new Error(name);
    return [name, await audio.decodeAudioData(await file.arrayBuffer())];
  }));
  gains = {};
  started = audio.currentTime + 0.05;
  for (const [name, buffer] of buffers) {
    const source = new AudioBufferSourceNode(audio, { buffer, loop: true, loopStart: LEAD, loopEnd: LEAD + LOOP });
    gains[name] = new GainNode(audio, { gain: 0 });
    source.connect(gains[name]).connect(audio.destination);
    source.start(started, LEAD);
  }
  mix();
}

function frame() {
  if (!playing()) return;
  const at = (Math.max(audio.currentTime - started, 0) % LOOP) / LOOP;
  head.style.transform = `translateX(${at * 100}%)`;
  requestAnimationFrame(frame);
}

function show(on) {
  demo.classList.toggle("playing", on);
  $("#play").setAttribute("aria-label", on ? "Pause" : "Play");
  if (on) requestAnimationFrame(frame);
}

$("#play").addEventListener("click", async () => {
  if (loading) return;
  if (playing()) { await audio.suspend(); show(false); return; }
  loading = true;
  status.textContent = "";
  try {
    if (!gains) await load();
    await audio.resume();
    show(true);
  } catch {
    audio?.close();
    audio = gains = undefined;
    status.textContent = "The sound did not load. Press play to try again.";
  }
  loading = false;
});

function choose(next) {
  take = next;
  demo.classList.toggle("is-before", take === "before");
  for (const b of all("[data-take]")) b.setAttribute("aria-pressed", b.dataset.take === take);
  $("#cardtext").textContent = TEXT[take];
  $("#cardbadge").textContent = take === "now" ? "✓" : "2";
  $("#demomark .badge").textContent = take === "now" ? "✓" : "2";
  mix();
}
for (const b of all("[data-take]")) b.addEventListener("click", () => choose(b.dataset.take));
$("#solo").addEventListener("click", () => {
  alone = !alone;
  $("#solo").setAttribute("aria-pressed", alone);
  demo.classList.toggle("alone", alone);
  mix();
});
addEventListener("keydown", (e) => {
  if (e.key.toLowerCase() === "b" && playing() && !e.metaKey && !e.ctrlKey && !e.altKey) choose(take === "now" ? "before" : "now");
});
