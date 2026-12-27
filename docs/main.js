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

const LOOP = 6.857142857; // four bars at 140 BPM
const LEAD = 0.5;         // the files start this much before the first bar

// ---- the story of one mark ----
const FROM = 0.235 * LOOP, LONG = 0.275 * LOOP; // the clip shows this part of the loop
const flow = $("#flow"), clip = $("#clip"), box = $("#boxbadge"), said = $("#said"), doing = $("#doing");
const pointer = $("#pointer"), head = $("#head"), status = $("#status");
const steps = all(".steps li"), words = all(".notes i"), lines = all(".diff code > *");
const WORDS = said.textContent;
const calm = matchMedia("(prefers-reduced-motion: reduce)").matches;
let run = 0; // a new number stops the story that plays

function step(n) { // 1 to 4; 0 is before the story and 5 after it
  steps.forEach((li, i) => {
    li.classList.toggle("now", i + 1 === n);
    li.classList.toggle("later", i + 1 > n);
  });
  $(".said").classList.toggle("now", n === 2);
  $(".said").classList.toggle("later", n < 2);
  $(".work").classList.toggle("now", n === 3);
  $(".work").classList.toggle("later", n < 3);
}
function shape(old) {
  clip.classList.toggle("was", old);
  $("#take").textContent = old ? "Take 9" : "Take 10";
}
function start() {
  step(0);
  shape(true);
  clip.classList.add("unmarked");
  clip.classList.remove("drag", "busy");
  pointer.setAttribute("class", "pointer");
  pointer.style.cssText = "";
  said.textContent = "What bothers you?";
  said.className = "empty";
  doing.textContent = "";
  for (const line of lines) line.classList.add("soon");
}
function end() {
  step(5);
  shape(false);
  clip.classList.remove("unmarked", "drag", "busy");
  pointer.setAttribute("class", "pointer");
  box.textContent = "✓";
  said.textContent = WORDS;
  said.className = "";
  doing.textContent = "Take 10 is ready";
  for (const line of lines) line.classList.remove("soon");
}

// The line passes the clip, and each word lights up in its turn.
let sweep = 0;
function pass() {
  const me = ++sweep, from = performance.now();
  const spans = words.map((word) => {
    const css = getComputedStyle(word), old = clip.classList.contains("was") ? 0 : 1;
    const left = parseFloat(css.getPropertyValue(`--l${old}`));
    return [left, left + parseFloat(css.getPropertyValue(`--w${old}`))];
  });
  head.style.opacity = 1;
  return new Promise((done) => {
    const frame = () => {
      const at = me === sweep ? (performance.now() - from) / (LONG * 1000) * 100 : 101;
      if (at > 100) {
        if (me === sweep) { head.style.opacity = 0; for (const word of words) word.classList.remove("on"); }
        done();
        return;
      }
      head.style.left = `${at}%`;
      words.forEach((word, i) => word.classList.toggle("on", at >= spans[i][0] && at < spans[i][1]));
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);
  });
}

async function story() {
  const me = ++run;
  const wait = (ms) => new Promise((go, stop) => setTimeout(() => (me === run ? go() : stop(story)), ms));
  try {
    stopVoice();
    start();
    await wait(500);
    pass();
    await wait(LONG * 1000 + 200);

    step(1);
    pointer.classList.add("move");
    pointer.style.cssText = "left: 4.2%; top: 3.1rem";
    await wait(950);
    pointer.classList.replace("move", "pull");
    pointer.style.cssText = "left: 96.2%; top: calc(100% - 1rem)";
    clip.classList.add("drag");
    void clip.offsetWidth;
    clip.classList.remove("unmarked");
    await wait(1200);
    clip.classList.remove("drag");
    box.textContent = "1";
    await wait(600);

    step(2);
    pointer.style.opacity = 0;
    said.className = "typing";
    said.textContent = "";
    for (const letter of WORDS) { said.textContent += letter; await wait(letter === " " ? 90 : 55); }
    await wait(500);
    $("#enter").classList.add("hit");
    await wait(220);
    $("#enter").classList.remove("hit");
    said.className = "";
    await wait(250);

    step(3);
    clip.classList.add("busy");
    box.textContent = "…";
    doing.textContent = "Reads the notes and the code";
    await wait(1300);
    doing.textContent = "Rewrites the singer";
    for (const line of lines) { line.classList.remove("soon"); await wait(380); }
    doing.textContent = "Builds and checks the song";
    await wait(1300);

    step(4);
    doing.textContent = "Take 10 is ready";
    clip.classList.remove("busy");
    box.textContent = "✓";
    shape(false);
    await wait(1300);
    await pass();
    await wait(300);
    end();
  } catch (stopped) {
    if (stopped !== story) throw stopped;
    $("#enter").classList.remove("hit");
  }
}

if (!calm) {
  start();
  const seen = new IntersectionObserver(([entry]) => {
    if (!entry.isIntersecting) return;
    seen.disconnect();
    story();
  }, { threshold: 0.6 });
  seen.observe(clip);
} else {
  $("#again").hidden = true;
}
$("#again").addEventListener("click", () => {
  clip.scrollIntoView({ block: "center" });
  story();
});

// ---- the same words, before and after ----
let voice, voices, sounding;
function stopVoice() {
  sounding?.stop();
  sounding = undefined;
  sweep++;
  head.style.opacity = 0;
  for (const word of words) word.classList.remove("on");
  for (const b of all("[data-hear]")) b.classList.remove("on");
}
for (const b of all("[data-hear]")) b.addEventListener("click", async () => {
  const again = b.classList.contains("on");
  stopVoice();
  if (again) return;
  const me = ++run;
  end();
  shape(b.dataset.hear === "before");
  b.classList.add("on");
  status.textContent = "";
  try {
    await codePause();
    voice ??= new AudioContext();
    await voice.resume();
    voices ??= Object.fromEntries(await Promise.all([["before", "009"], ["after", "010"]].map(async ([name, take]) => {
      const file = await fetch(`audio/${take}-voice.m4a`);
      if (!file.ok) throw new Error(name);
      return [name, await voice.decodeAudioData(await file.arrayBuffer())];
    })));
    if (me !== run || !b.classList.contains("on")) return;
    const source = new AudioBufferSourceNode(voice, { buffer: voices[b.dataset.hear] });
    source.connect(voice.destination);
    source.start(0, LEAD + FROM, LONG);
    sounding = source;
    await pass();
    if (sounding === source) stopVoice();
  } catch {
    voices = undefined;
    b.classList.remove("on");
    status.textContent = "The sound did not load. Press the button to try again.";
  }
});

// ---- the code section: one track alone, and the line of the note that sounds ----
const PARTS = ["bass", "kick", "voice"];
const player = $("#player"), codeStatus = $("#codestatus");
let codeAudio, codeGains, codeStarted = 0, part = "bass", codeLoading = false;

const codePlaying = () => codeAudio?.state === "running" && player.classList.contains("playing");

function codeMix() {
  if (codeGains) for (const name of PARTS) codeGains[name].gain.setTargetAtTime(name === part ? 1 : 0, codeAudio.currentTime, 0.012);
}

async function codeLoad() {
  codeAudio = new AudioContext();
  const buffers = await Promise.all(PARTS.map(async (name) => {
    const file = await fetch(`audio/010-${name}.m4a`);
    if (!file.ok) throw new Error(name);
    return [name, await codeAudio.decodeAudioData(await file.arrayBuffer())];
  }));
  codeGains = {};
  codeStarted = codeAudio.currentTime + 0.05;
  for (const [name, buffer] of buffers) {
    const source = new AudioBufferSourceNode(codeAudio, { buffer, loop: true, loopStart: LEAD, loopEnd: LEAD + LOOP });
    codeGains[name] = new GainNode(codeAudio, { gain: 0 });
    source.connect(codeGains[name]).connect(codeAudio.destination);
    source.start(codeStarted, LEAD);
  }
  codeMix();
}

const STARTS = Object.fromEntries(PARTS.map((name) => [name,
  all(`[data-source=${name}] [data-at]`).flatMap((line) => line.dataset.at.split(" ").map((at) => [Number(at), line])).sort((a, b) => a[0] - b[0])]));

let lit;
function codeFrame() {
  if (!codePlaying()) return;
  const at = (Math.max(codeAudio.currentTime - codeStarted, 0) % LOOP) / LOOP * 100;
  const line = STARTS[part].findLast(([start]) => start <= at)?.[1];
  if (line !== lit) {
    lit?.classList.remove("now");
    line?.classList.add("now");
    lit = line;
    if (line) {
      // Scroll only the list, never the page.
      const list = line.closest("pre");
      list.scrollTop = line.offsetTop - list.clientHeight / 2;
    }
  }
  requestAnimationFrame(codeFrame);
}

async function codePause() {
  if (codePlaying()) await codeAudio.suspend();
  player.classList.remove("playing");
  $("#codeplay").setAttribute("aria-label", "Play this code");
}

$("#codeplay").addEventListener("click", async () => {
  if (codeLoading) return;
  if (codePlaying()) { await codePause(); return; }
  codeLoading = true;
  codeStatus.textContent = "";
  stopVoice();
  try {
    if (!codeGains) await codeLoad();
    await codeAudio.resume();
    player.classList.add("playing");
    $("#codeplay").setAttribute("aria-label", "Pause");
    requestAnimationFrame(codeFrame);
  } catch {
    codeAudio?.close();
    codeAudio = codeGains = undefined;
    codeStatus.textContent = "The sound did not load. Press play to try again.";
  }
  codeLoading = false;
});
for (const b of all("[data-part]")) b.addEventListener("click", () => {
  part = b.dataset.part;
  for (const other of all("[data-part]")) other.setAttribute("aria-pressed", other === b);
  for (const source of all("[data-source]")) source.hidden = source.dataset.source !== part;
  $("#code h2").textContent = `This text is the ${part}.`;
  codeMix();
});
