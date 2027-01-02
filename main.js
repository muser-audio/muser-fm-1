// The page: the library on the left, what the FM-1 is to hold on the right; "sync" builds a bank of it (bank.js) and sends it whole.
import { Updater } from "./lib/fm1ota.js";
import { productOf, logicalImage, checkUfw, sha256hex } from "./lib/fm1pkg.js";
import { findCompanions, Companion, crc32 } from "./lib/companion/companion.js";
import { parse, compose, measure, MAX_SOUNDS } from "./bank.js";
import { idOf, parseSong, toMidi } from "./song.js";

const TEXT = {
  zh: { lead: "先装引擎，再插音色和循环。循环要用的乐器会自动插上，主音留给你弹。", other: "English", shelf: "音色", machine: "你的 FM-1", connect: "连接 FM-1", install: "安装引擎",
    find: "找音色", all: "全部", pad: "铺底", bass: "贝斯", lead_: "主音", keys: "键盘", pluck: "拨弦", bell: "钟琴", bow: "弓弦", wind: "吹管", voice: "人声", drum: "鼓", fx: "音效", more: "再看 {n} 个",
    put: "插入", out: "拔出", listen: "试听", stop: "停", up: "上移", down: "下移", starter: "推荐组合", clear: "全部拔出",
    count: "{n} 个音色", room: "已用 {used} KB，还剩 {left} KB", over: "超出 {over} KB，请拔出几个", plus: "占 <b>+{n} KB</b>", shares: "共用波表，只占 <b>+{n} KB</b>", waves: "波表",
    empty: "还没有音色。从左边插几个进来。", sync: "同步到 FM-1", same: "和 FM-1 里的一样", needConnect: "连接 FM-1 后才能同步", diff: "新增 {add}，移除 {del}，更新 {upd}", moved: "只改了顺序",
    idle: "用 USB 数据线把 FM-1 直接接到电脑，然后点连接。", nomidi: "这个浏览器不支持。请用电脑上的 Chrome 或 Edge 打开。", denied: "没有获得 MIDI 权限。请在地址栏的网站设置里允许 MIDI，再点连接。",
    looking: "正在找 FM-1…", notfound: "没找到 FM-1。检查数据线，关掉占用 MIDI 的其他软件和网页，再试一次。", other_: "FM-1 现在运行的是别的固件（{id}）。先装 muser 引擎。", old: "FM-1 里的引擎和这个页面的版本不同。更新引擎后才能同步。", loader: "FM-1 停在更新模式。点安装引擎，把它装完。",
    reading: "正在读取 FM-1 里的音色…", ready: "已连接，里面有 {n} 个音色。", fresh: "引擎已就绪，还没有音色。我们先放了一组，改好后点同步。", kept: "引擎已就绪，还没有音色。你上次选的已经放回来了，点同步即可。", sending: "正在写入，别拔线…", sent: "完成，可以弹了。", gone: "FM-1 断开了。插好后再点连接。",
    fetching: "正在下载…", verify: "FM-1 正在检查安装包…", loading: "正在切换到更新模式…", write: "正在写入引擎，别拔线、别关机…", reboot: "FM-1 正在重启…", installed: "引擎装好了。", failed: "出错了：{why}", retry: "中途停止了。重新插线，再点一次安装引擎，会接着装完。",
    confirmH: "安装 muser 引擎", confirm1: "它会替换 FM-1 现在的固件。原来固件里保存的音色和工程可能会丢失，需要的话请先用那个固件自己的工具备份。", confirm2: "安装大约需要一分钟。完成前不要拔线、关机或关闭页面。", cancel: "取消",
    risk: "这是第三方固件，与 M-VAVE 无关，风险自负。只适用于 FM-1。", stock: "恢复官方固件", again: "重新安装引擎", buttons: "按键说明", credit: "源代码和许可证", unknown: "不在音色库里", sets: "组合", inside: "FM-1 里的", setname: "给现在这组起个名字", setsave: "存为组合", setover: "覆盖", setdel: "删除组合", sure: "删除组合“{name}”？里面的音色不会从音色库或 FM-1 里消失。", edited: "已连接，里面有 {n} 个音色。你上次没同步的改动还留着；想看机器里现在的，点“FM-1 里的”。",
    songs: "循环", songsread: "重新读取", songhint: "在 FM-1 上按住 SEQ，点前 8 个白键之一就播放；按住那个键约 1 秒，把你录的循环存进去。", findloop: "找循环", four: "四踩舞曲", breaks: "碎拍", hiphop: "嘻哈", pop: "流行 · 摇滚 · 爵士", latin: "拉丁 · 雷鬼 · 非洲", world: "民族", slow: "氛围", builtin: "自带", queued: "待同步", yours: "主音：{name}", lacks: "缺 {names}", fetch: "补上", places: "FM-1 只有 8 个位置，空位还有 {free} 个。请先删掉几条循环", loopsto: "写入 {n} 条循环", sentloops: "完成。按住 SEQ，点第 {n} 个白键就播放新循环。", bars: "{n} 小节 · {tempo} BPM", midi: "下载 MIDI", songdel: "删除循环", surely: "从 FM-1 里删除循环 {n}？删掉就找不回来了。", lost: "未知音色", close: "关闭" },
  en: { lead: "Put the engine in first, then plug in sounds and loops. A loop brings the instruments it needs and leaves the lead to you.", other: "中文", shelf: "Sounds", machine: "Your FM-1", connect: "Connect FM-1", install: "Install engine",
    find: "Find a sound", all: "All", pad: "Pads", bass: "Basses", lead_: "Leads", keys: "Keys", pluck: "Plucks", bell: "Bells", bow: "Bowed", wind: "Winds", voice: "Voices", drum: "Drums", fx: "Effects", more: "{n} more",
    put: "Plug in", out: "Take out", listen: "Listen", stop: "Stop", up: "Move up", down: "Move down", starter: "Starter set", clear: "Take all out",
    count: "{n} sounds", room: "{used} KB used, {left} KB free", over: "{over} KB too much: take some out", plus: "takes <b>+{n} KB</b>", shares: "shared waves, only <b>+{n} KB</b>", waves: "Waves",
    empty: "No sounds yet. Plug some in from the left.", sync: "Sync to FM-1", same: "Same as in the FM-1", needConnect: "Connect the FM-1 to sync", diff: "{add} added, {del} removed, {upd} updated", moved: "Only the order changed",
    idle: "Connect the FM-1 straight to the computer with a USB data cable, then press Connect.", nomidi: "This browser can't do it. Open the page in Chrome or Edge on a computer.", denied: "MIDI was not allowed. Allow it in the site settings (address bar), then press Connect again.",
    looking: "Looking for the FM-1…", notfound: "No FM-1 found. Check the cable, close other programs and pages that use MIDI, and try again.", other_: "The FM-1 runs another firmware ({id}). Install the muser engine first.", old: "The engine in the FM-1 is another version than this page's. Update it to sync.", loader: "The FM-1 is waiting in update mode. Press Install engine to finish it.",
    reading: "Reading the sounds in the FM-1…", ready: "Connected, with {n} sounds in it.", fresh: "The engine is ready, with no sounds yet. Here is a set to start with: change it, then sync.", kept: "The engine is ready, with no sounds yet. Your last choice is back: press sync.", sending: "Writing. Don't unplug it…", sent: "Done. Play!", gone: "The FM-1 was disconnected. Plug it in and press Connect.",
    fetching: "Downloading…", verify: "The FM-1 checks the package…", loading: "Switching to update mode…", write: "Writing the engine. Don't unplug it or switch it off…", reboot: "The FM-1 restarts…", installed: "The engine is installed.", failed: "That went wrong: {why}", retry: "It stopped halfway. Replug the cable and press Install engine again: it goes on from there.",
    confirmH: "Install the muser engine", confirm1: "It replaces the firmware in the FM-1. Sounds and projects saved by that firmware may be lost: back them up with its own tools first if you need them.", confirm2: "It takes about a minute. Until it is done, don't unplug the FM-1, switch it off or close the page.", cancel: "Cancel",
    risk: "Community firmware, not by M-VAVE, at your own risk. Only for the FM-1.", stock: "Back to the official firmware", again: "Install the engine again", buttons: "What the buttons do", credit: "Source and licences", unknown: "not in the library", sets: "Sets", inside: "In the FM-1", setname: "Name this set", setsave: "Save as a set", setover: "Replace", setdel: "Delete the set", sure: "Delete the set “{name}”? Its sounds stay in the library and in the FM-1.", edited: "Connected, with {n} sounds in it. What you changed and did not sync is still here; for what is in it now, choose “In the FM-1”.",
    songs: "Loops", songsread: "Read again", songhint: "On the FM-1 hold SEQ and tap one of the first 8 white keys to play a loop; hold that key for about a second to keep the one you recorded.", findloop: "Find a loop", four: "Four on the floor", breaks: "Breakbeat", hiphop: "Hip-hop", pop: "Pop, rock, jazz", latin: "Latin, reggae, afro", world: "World", slow: "Ambient", builtin: "comes with it", queued: "not synced", yours: "For the lead: {name}", lacks: "needs {names}", fetch: "Plug in", places: "The FM-1 has 8 places and {free} are free: delete some loops first", loopsto: "{n} loops to write", sentloops: "Done. Hold SEQ and tap white key {n} to play what is new.", bars: "{n}-bar loop · {tempo} BPM", midi: "Download MIDI", songdel: "Delete the loop", surely: "Delete loop {n} from the FM-1? There is no way back.", lost: "unknown sound", close: "Close" },

};
// what the buttons do (firmware/app.c): [heading, [[buttons, what]]]
const KEYS = {
  zh: [
    ["弹奏", [["PRESET", "换音色"], ["K1–K4", "调音色的四个参数，名字看屏幕"], ["ALGO / SELECT", "延迟 / 混响"], ["OCT− / OCT+", "降 / 升八度，灯亮表示不在原位"], ["鼓组", "多数鼓组：底鼓是第 5 个白键，军鼓第 6 个白键，闭镲、开镲是第 6、第 8 个黑键"]]],
    ["录循环", [["REC", "开始，弹第一个音才开始录；再按一次录完并循环播放。播放时按，叠录一层；再按停止叠录"], ["按住 REC 1 秒", "撤销最近录的一层"], ["PLAY", "停止 / 从头播放"], ["按住 PLAY 1 秒", "清空循环"], ["换音色再录", "成为新的一轨，最多同时用 4 个音色"], ["SEQ", "循环设置；打开时转 PRESET，只换当前这一轨的音色"]]],
    ["换循环 / 存循环", [["按住 SEQ + 点一下白键", "换循环：前 8 个白键各是一条，点了马上播放；当前没存的会被替换"], ["按住 SEQ + 按住白键 1 秒", "存循环：把当前的存到这个白键，会覆盖原来的"], ["按住 SEQ", "看 8 个位置里有什么"]]],
    ["设置页（再按一次或按 HOME 返回）", [["", "K1", "K2", "K3", "K4"], ["ENV", "起音", "衰减", "保持", "释放"], ["EDIT", "滤波", "共振", "过载", "音量"], ["LFO", "颤音", "颤音速度", "哇音", "哇音速度"], ["FX", "延迟时间", "重复", "混响长度", "合唱"], ["ARP", "琶音方式", "速率", "八度", "保持"], ["GLO", "调", "音阶", "速度", "和弦"], ["SEQ", "速度", "对齐", "节拍声", "循环音量"]]],
    ["其他", [["SAVE", "保存当前音色的旋钮设置；按住 1 秒恢复原样"], ["按住 ARP", "开 / 关琶音"], ["按住 SEL + 点一下白键", "选收藏的音色，共 16 个"], ["按住 SEL + 按住白键 1 秒", "把当前音色收藏到这个键"], ["HOME", "回到画面，再按看参数；按住 1 秒立即静音"]]],
  ],
  en: [
    ["Playing", [["PRESET", "another sound"], ["K1–K4", "the sound's four macros, named on the screen"], ["ALGO / SELECT", "delay / reverb"], ["OCT− / OCT+", "an octave down / up; lit when the keys are moved"], ["Drum kits", "most of them: kick on the 5th white key, snare on the 6th; closed and open hat on the 6th and 8th black key"]]],
    ["Recording a loop", [["REC", "ready: the first note starts it. Again: it ends and plays round. While it plays: record a layer over it, and again to stop"], ["Hold REC 1 s", "take the last layer back"], ["PLAY", "stop / play from the start"], ["Hold PLAY 1 s", "clear the loop"], ["Another sound, then REC", "a new track; up to 4 sounds at once"], ["SEQ", "loop settings; while open, PRESET changes only this track's sound"]]],
    ["Changing and keeping loops", [["Hold SEQ + tap a white key", "change the loop: each of the first 8 white keys has one, and it plays at once; a loop you have not kept is replaced"], ["Hold SEQ + hold a white key 1 s", "keep the loop on this key, over what was there"], ["Hold SEQ", "see what is in the 8 places"]]],
    ["Pages (the same button or HOME goes back)", [["", "K1", "K2", "K3", "K4"], ["ENV", "attack", "decay", "sustain", "release"], ["EDIT", "cutoff", "resonance", "drive", "level"], ["LFO", "vibrato", "its speed", "wobble", "its speed"], ["FX", "delay time", "repeats", "reverb time", "chorus"], ["ARP", "mode", "rate", "octaves", "hold"], ["GLO", "key", "scale", "tempo", "chord"], ["SEQ", "tempo", "grid", "click", "loop volume"]]],
    ["More", [["SAVE", "keep this sound's settings; hold 1 s: as it was made"], ["Hold ARP", "arpeggiator on / off"], ["Hold SEL + tap a white key", "pick one of 16 favourites"], ["Hold SEL + hold a white key 1 s", "keep this sound there"], ["HOME", "back to the picture, again for the macros; hold 1 s: silence"]]],
  ],
};
const IS_OTA = (id) => /^ota-/i.test(id.model);           // an FM-1 in update mode
const KINDS = ["keys", "pluck", "bow", "wind", "voice", "bell", "drum", "lead", "pad", "bass", "fx"], BEATS = ["four", "breaks", "hiphop", "pop", "latin", "world", "slow"], PAGE = 60;
const $ = (id) => document.getElementById(id);
const store = { get(k) { try { return localStorage.getItem(k); } catch { return null; } }, set(k, v) { try { localStorage.setItem(k, v); } catch { /* not kept, then */ } } };
let lang = store.get("lang") || (navigator.language.startsWith("zh") ? "zh" : "en");
const t = (key, values = {}) => TEXT[lang][key].replace(/\{(\w+)\}/g, (_, k) => values[k]);
const kb = (bytes) => (bytes / 1024).toFixed(bytes < 10240 ? 1 : 0);
const el = (tag, props = {}, ...children) => { const e = Object.assign(document.createElement(tag), props); e.append(...children); return e; };

let lib, own, sizes, byId;
let wanted = [];                 // { id, name, size, tables, kind, bytes? }: bytes only for one the library does not have
let device = null;               // { midi, companion, output, name, bank, sounds, tables }: an FM-1 with our engine
let access = null, busy = false, said = ["idle"], kind = "all", beat = "all", shown = PAGE, tab = "sounds";
let queued = [];                 // the loops to be written at the next sync, by id

/* ---- what is said ---- */
const FAILS = new Set(["nomidi", "denied", "notfound", "gone", "failed", "retry"]);
function say(key, values) {
  said = [key, values];
  const fail = FAILS.has(key);
  $("status").textContent = fail ? "" : t(key, values);
  $("alert").textContent = fail ? t(key, values) : "";
}
const progress = (x) => { $("progress").hidden = x == null; if (x != null) $("progress").value = x; };

/* ---- pictures: until a sound has its own, its kind's figure, varied by its name ---- */
function picture(s) {
  let seed = crc32(new TextEncoder().encode(s.id));
  const dice = (n) => { seed = Math.imul(seed ^ seed >>> 15, 0x2c1b3c6d) + 0x9e3779b9 >>> 0; return seed / 2 ** 32 * n; };
  const many = (n, f) => Array.from({ length: n }, (_, i) => f(i)).join("");
  const path = (f) => "M" + Array.from({ length: 61 }, (_, i) => `${i * 3} ${f(i / 60).toFixed(1)}`).join("L");
  const a = 1 + dice(3), b = dice(6.28), c = 3 + Math.floor(dice(5));
  const draw = {
    pad: () => many(4, (i) => `<path d="${path((x) => 24 + i * 13 + (9 - i) * Math.sin(x * 6.28 * a * .6 + b + i * .7))}L180 74L0 74Z" fill-opacity=".22"/>`),
    bass: () => many(7, (i) => { const h = 14 + dice(52); return `<rect x="${8 + i * 24}" y="${74 - h}" width="18" height="${h}"/>`; }),
    lead: () => `<path d="${path((x) => 37 + 25 * Math.sin(x * 6.28 * a + b) * Math.sin(x * 3.14))}" fill="none" stroke="#17130f" stroke-width="7" stroke-linejoin="round"/>`,
    keys: () => many(9, (i) => `<rect x="${3 + i * 20}" y="${dice(1) < .4 ? 14 : 0}" width="16" height="${36 + dice(30)}" rx="2"/>`),
    pluck: () => many(6, (i) => `<path d="${path((x) => 8 + i * 12 + (dice(1), 7) * Math.exp(-x * (3 + i)) * Math.sin(x * 40 * (a + i * .2)))}" fill="none" stroke="#17130f" stroke-width="2.5"/>`),
    bell: () => { const x = 45 + dice(90), y = 20 + dice(34); return many(c + 2, (i) => `<circle cx="${x}" cy="${y}" r="${5 + i * i * 2.6 + i * 6}" fill="none" stroke="#17130f" stroke-width="${6 - Math.min(4, i)}"/>`); },
    fx: () => many(26, () => `<rect x="${Math.floor(dice(30)) * 6}" y="${Math.floor(dice(12)) * 6}" width="${6 + Math.floor(dice(5)) * 6}" height="6"/>`),
  }[s.kind];
  return `<svg viewBox="0 0 180 74" preserveAspectRatio="none" aria-hidden="true" fill="#17130f">${draw ? draw() : ""}</svg>`;
}

/* ---- the library and the slots ---- */
const weigh = (sounds) => measure(sounds, sizes, own);
function cartridge(s) {
  const inside = wanted.some((w) => w.id === s.id), grows = weigh([...wanted, entry(s)]).bytes - weigh(wanted).bytes;
  const li = el("li", { className: `cart${inside ? " in" : ""}`, title: [s.about, s.license].filter(Boolean).join(" · ") });
  li.style.setProperty("--hue", `var(--${s.kind})`);
  const label = el("div", { className: "label", innerHTML: s.picture ? "" : picture(s) });        // drawn here, of numbers only
  if (s.picture) {                           // its own: still, moving while it is listened to or pointed at
    const file = `pictures/${s.id.replaceAll("/", ".")}`, film = el("video", { src: `${file}.mp4`, poster: `${file}.png`, muted: true, loop: true, playsInline: true, preload: "none" });
    film.setAttribute("aria-hidden", "true");
    if (playing === s.id) film.play().catch(() => {});
    li.onmouseenter = () => film.play().catch(() => {});
    li.onmouseleave = () => { if (playing !== s.id) film.pause(); };
    label.append(film);
  }
  label.append(el("div", { className: "name" }, s.name, el("span", { className: "zh" }, lang === "zh" ? s.zh : s.id.split("/").at(-2))));
  const put = el("button", { type: "button", className: "put", textContent: t(inside ? "out" : "put"), disabled: busy, onclick: () => (inside ? take(s.id) : insert(s)) });
  const play = el("button", { type: "button", textContent: playing === s.id ? "■" : "▶", onclick: () => listen(s.id) });
  put.setAttribute("aria-label", `${put.textContent}: ${s.name}`);
  play.setAttribute("aria-label", `${t(playing === s.id ? "stop" : "listen")}: ${s.name}`);
  const size = el("div", { className: "size", innerHTML: inside ? "&nbsp;" : t(s.tables.some((id) => !own.has(id)) && grows < 4096 ? "shares" : "plus", { n: kb(grows) }) });
  li.append(label, el("div", { className: "row" }, put, play), size);
  return li;
}
const rack = { drum: 2, bass: 1 };             // where its notes are in the picture: pads above, drums below
function score(l) {                            // the notes of a loop, as they come
  const length = l.bars * 384, rows = [[], [], []];
  for (const s of l.parts) rows[rack[s.kind] ?? 0].push(...s.notes.map((n) => ({ ...n, kind: s.kind })));
  const top = [4, 52, 84], high = [44, 28, 44];
  return `<svg viewBox="0 0 192 132" preserveAspectRatio="none" aria-hidden="true">${[1, 2, 3].map((i) => `<path d="M${48 * i} 0V132" stroke="#fff6ec" stroke-opacity=".16"/>`).join("")}${rows.map((notes, r) => {
    const keys = [...new Set(notes.map((n) => n.key))].sort((a, b) => b - a), step = high[r] / Math.max(3, keys.length);
    return notes.map((n) => `<rect x="${(n.at / length * 192).toFixed(1)}" y="${(top[r] + keys.indexOf(n.key) * step).toFixed(1)}" width="${Math.max(1.6, (r === 2 ? 10 : Math.min(n.length, length - n.at)) / length * 192 - .6).toFixed(1)}" height="${(step * .72).toFixed(1)}" fill="var(--${r === 2 ? "drum" : r ? "bass" : "pad"})" fill-opacity="${(.45 + n.velocity / 230).toFixed(2)}"/>`).join("");
  }).join("")}</svg>`;
}
const loopIn = (l) => device?.songs.find((x) => x.loop === l);
function loopCard(l) {
  const inside = queued.includes(l.id) || !!loopIn(l), need = lack(l.sounds), grows = weigh([...wanted, ...need]).bytes - weigh(wanted).bytes, on = playing === `loop.${l.id}`;
  const li = el("li", { className: `cart loop${inside ? " in" : ""}` });
  const label = el("div", { className: "label", innerHTML: score(l) });       // drawn here, of numbers only
  if (on) { const head = el("i", { className: "head" }); head.style.animationDuration = `${l.bars * 240 / l.tempo}s`; label.append(head); }
  const names = l.sounds.map((id) => id && byId.get(id).name);
  label.append(el("div", { className: "name" }, lang === "zh" ? l.zh : l.name, el("span", { className: "zh" }, `${l.style} · ${t("bars", { n: l.bars, tempo: l.tempo })}`)));
  const put = el("button", { type: "button", className: "put", textContent: t(inside ? "out" : "put"), disabled: busy, onclick: () => (inside ? unplug(l) : plug(l)) });
  const play = el("button", { type: "button", textContent: on ? "■" : "▶", onclick: () => listen(`loop.${l.id}`) });
  put.setAttribute("aria-label", `${put.textContent}: ${l.name}`);
  play.setAttribute("aria-label", `${t(on ? "stop" : "listen")}: ${l.name}`);
  li.append(label, el("p", { className: "with" }, names.slice(0, 3).filter(Boolean).join(" + "), el("br"), el("b", {}, t("yours", { name: names[3] }))), el("div", { className: "row" }, put, play),
    el("div", { className: "size", innerHTML: inside || !need.length ? "&nbsp;" : t("plus", { n: kb(grows) }) }));
  return li;
}
function plug(l) {
  const need = lack(l.sounds);
  if (wanted.length + need.length > MAX_SOUNDS) return;
  queue([...queued, l.id]);
  change([...wanted, ...need]);
}
function unplug(l) {
  if (queued.includes(l.id)) { queue(queued.filter((id) => id !== l.id)); return draw(); }
  drop1(loopIn(l));
}
const drop1 = (x) => confirm(t("surely", { n: x.n })) && locked(async () => { await device.companion.remove(x.index); await readSongs(); });
const queue = (next) => { queued = next; store.set("loops", JSON.stringify(next)); };
const lack = (list) => [...new Set(list)].filter((id) => byId.has(id) && !wanted.some((w) => w.id === id)).map((id) => entry(byId.get(id)));       // those of them that are not plugged in
function drawLibrary() {
  const loops = tab === "loops";
  for (const [id, on] of [["tabsounds", !loops], ["tabloops", loops]]) $(id).setAttribute("aria-pressed", on);
  $("kinds").replaceChildren(...["all", ...(loops ? BEATS : KINDS)].map((k) => {
    const b = el("button", { type: "button", textContent: t(k === "lead" ? "lead_" : k), onclick: () => { if (loops) beat = k; else kind = k; shown = PAGE; drawLibrary(); } });
    b.setAttribute("aria-pressed", k === (loops ? beat : kind));
    return b;
  }));
  $("find").placeholder = t(loops ? "findloop" : "find");
  $("find").setAttribute("aria-label", $("find").placeholder);
  const words = $("find").value.trim().toLowerCase();
  if (loops) {
    $("library").replaceChildren(...lib.loops.filter((l) => (beat === "all" || l.beat === beat) && [l.name, l.zh, l.style, ...l.sounds.map((id) => id && `${byId.get(id).name} ${byId.get(id).zh}`)].join(" ").toLowerCase().includes(words)).map(loopCard));
    $("more").hidden = true;
    return;
  }
  const found = lib.sounds.filter((s) => (kind === "all" || s.kind === kind) && `${s.name} ${s.zh} ${s.id} ${s.about}`.toLowerCase().includes(words));
  $("library").replaceChildren(...found.slice(0, shown).map(cartridge));
  $("more").hidden = found.length <= shown;
  $("more").textContent = t("more", { n: found.length - shown });
}
let dragged = null;
function slot(s, i) {
  const li = el("li", { draggable: !busy, className: device && !device.sounds.some((d) => d.id === s.id) ? "new" : "", title: byId.has(s.id) ? "" : t("unknown") });
  li.style.setProperty("--hue", `var(--${s.kind || "fx"})`);
  const button = (text, label, act, off) => { const b = el("button", { type: "button", className: "tiny", textContent: text, disabled: busy || off, onclick: act }); b.setAttribute("aria-label", `${t(label)}: ${s.name}`); return b; };
  li.append(el("span", { className: "no" }, i + 1), el("span", { className: "dot" }), el("span", { className: "name" }, s.name),
    button("▲", "up", () => move(i, i - 1), i === 0), button("▼", "down", () => move(i, i + 1), i === wanted.length - 1), button("✕", "out", () => take(s.id)));
  li.addEventListener("dragstart", () => { dragged = i; });
  li.addEventListener("dragover", (e) => { if (dragged != null) { e.preventDefault(); li.classList.add("over"); } });
  li.addEventListener("dragleave", () => li.classList.remove("over"));
  li.addEventListener("drop", (e) => { e.preventDefault(); if (dragged != null) move(dragged, i); dragged = null; });
  li.addEventListener("dragend", () => { dragged = null; li.classList.remove("over"); });
  return li;
}
function changes() {
  const inside = new Map((device?.sounds || []).map((s) => [s.id, s]));
  const add = wanted.filter((s) => !inside.has(s.id)).length, del = [...inside.keys()].filter((id) => !wanted.some((w) => w.id === id)).length;
  const upd = wanted.filter((s) => inside.has(s.id) && byId.has(s.id) && crc32(inside.get(s.id).bytes) !== byId.get(s.id).crc).length;
  return { add, del, upd, moved: !add && !del && wanted.some((s, i) => device?.sounds[i]?.id !== s.id) };
}
function drawMachine() {
  const w = weigh(wanted), room = lib.engine.room, over = w.bytes > room, d = changes(), same = !d.add && !d.del && !d.upd && !d.moved, free = device ? device.free.length : 8, many = queued.length > free;
  $("slots").replaceChildren(...(wanted.length ? wanted.map(slot) : [el("li", { className: "empty", textContent: t("empty") })]));
  $("count").textContent = t("count", { n: wanted.length });
  const block = (bytes, hue) => { const i = el("i"); i.style.cssText = `width:${bytes / Math.max(room, w.bytes) * 100}%;--hue:${hue}`; return i; };
  $("blocks").replaceChildren(block(w.forSounds, "var(--orange)"), ...w.tables.map((id, i) => block(sizes.get(id), ["var(--pad)", "var(--bass)", "var(--lead)", "var(--keys)"][i % 4])));
  for (const id of ["blocks", "room"]) $(id).classList.toggle("over", over);
  $("room").textContent = over ? t("over", { over: kb(w.bytes - room) }) : t("room", { used: kb(w.bytes), left: kb(room - w.bytes) });
  $("sync").textContent = t("sync");
  $("sync").disabled = busy || !device || over || many || (same && !queued.length);
  $("change").textContent = many ? t("places", { free }) : !device ? t("needConnect") : same && !queued.length ? t("same") : [same ? "" : d.moved && !d.upd ? t("moved") : t("diff", d), queued.length ? t("loopsto", { n: queued.length }) : ""].filter(Boolean).join(" · ");
  $("lamp").classList.toggle("on", !!device);
  $("connect").hidden = !!device;
  drawSets();
  drawSongs();
  for (const id of ["connect", "install", "clear", "again", "setname", "setsave"]) $(id).disabled = busy;
}
function draw() { drawLibrary(); drawMachine(); }
const ids = (sounds) => JSON.stringify(sounds.map((s) => s.id));
const keep = (edited) => { store.set("wanted", ids(wanted)); store.set("edited", edited ? "1" : ""); };        // edited: not in the FM-1 yet
function change(next) { if (busy) return; wanted = next; keep(true); draw(); }
const known = (list) => list.filter((id) => byId.has(id)).map((id) => entry(byId.get(id)));
function saved(key, or) { try { const v = JSON.parse(store.get(key)); return Array.isArray(v) ? v : or; } catch { return or; } }
const entry = (s) => ({ id: s.id, name: s.name, size: s.bytes, tables: s.tables, kind: s.kind });
const insert = (s) => { if (wanted.length < MAX_SOUNDS) change([...wanted, entry(s)]); };
const take = (id) => change(wanted.filter((s) => s.id !== id));
const move = (from, to) => { const next = [...wanted]; next.splice(to, 0, ...next.splice(from, 1)); change(next); };
const starter = () => lib.sounds.filter((s) => s.starter).map(entry);
const inDevice = () => device.sounds.map((s) => (byId.has(s.id) ? entry(byId.get(s.id)) : { id: s.id, name: s.name, size: s.bytes.length, tables: s.tables, bytes: s.bytes }));

/* ---- sets: the user's own, by name, in this browser: [{ name, ids }] ---- */
const sets = () => saved("sets", []).filter((x) => typeof x?.name === "string" && Array.isArray(x.ids));
function drawSets() {
  const chip = (name, sounds) => el("button", { type: "button", textContent: `${name} ${sounds.length}`, disabled: busy, ariaPressed: String(ids(sounds) === ids(wanted)), onclick: () => change(sounds) });
  $("setlist").replaceChildren(...(device?.sounds.length ? [chip(t("inside"), inDevice())] : []), chip(t("starter"), starter()), ...sets().map((x) => {
    const del = el("button", { type: "button", className: "tiny", textContent: "✕", disabled: busy, onclick: () => { if (confirm(t("sure", { name: x.name }))) { store.set("sets", JSON.stringify(sets().filter((y) => y.name !== x.name))); drawSets(); } } });
    del.setAttribute("aria-label", `${t("setdel")}: ${x.name}`);
    return el("span", { className: "set" }, chip(x.name, known(x.ids)), del);
  }));
  $("setsave").textContent = t(sets().some((x) => x.name === $("setname").value.trim()) ? "setover" : "setsave");
}
function saveSet(e) {
  e.preventDefault();
  const name = $("setname").value.trim(), all = sets(), at = all.findIndex((x) => x.name === name), one = { name, ids: wanted.map((s) => s.id) };
  if (!name || !wanted.length) return $("setname").focus();
  if (at < 0) all.push(one); else all[at] = one;
  store.set("sets", JSON.stringify(all));
  $("setname").value = "";
  drawSets();
}

/* ---- the loops kept in the FM-1 ---- */
async function readSongs() {
  const songs = [], free = [];
  for (const f of await device.companion.files()) {
    const n = Number(/^loop-(\d+)\.song$/.exec(f.name)?.[1]), bytes = n && f.size ? await device.companion.read(f.index) : null, song = bytes && parseSong(bytes);
    if (song) songs.push({ n, index: f.index, loop: lib.loops.find((l) => l.data.length === bytes.length && l.data.every((b, i) => b === bytes[i])), ...song });
    else if (n) free.push({ n, index: f.index });
  }
  device.songs = songs;
  device.free = [...free.filter((f) => f.n > 1), ...free.filter((f) => f.n === 1)];        // the first last: the loop of the firmware is there
}
function drawSongs() {
  $("songs").hidden = !device && !queued.length;
  $("songsread").hidden = !device;
  $("songsread").disabled = busy;
  const known = new Map([...lib.sounds, ...(device?.sounds || [])].map((s) => [idOf(s.id), s]));
  const row = (n, name, about, list, ...buttons) => {
    const need = lack(list);
    if (need.length) buttons.unshift(el("button", { type: "button", textContent: t("fetch"), disabled: busy, onclick: () => change([...wanted, ...lack(list)]) }));
    return el("li", { title: name }, el("b", {}, n), el("span", { className: "what" }, name, el("br"), el("small", {}, need.length ? t("lacks", { names: need.map((s) => s.name).join(", ") }) : about)), ...buttons);
  };
  const title = (l) => (lang === "zh" ? l.zh : l.name), times = (x) => t("bars", { n: x.bars, tempo: x.tempo }), tiny = (label, act) => { const b = el("button", { type: "button", className: "tiny", textContent: "✕", disabled: busy, onclick: act }); b.setAttribute("aria-label", label); return b; };
  const rows = (device?.songs || []).map((x) => {
    const what = x.sounds.map((s) => { const one = known.get(s.id); return { name: one?.name || t("lost"), drums: byId.get(one?.id)?.kind === "drum" }; }), names = x.loop ? title(x.loop) : what.map((w) => w.name).join(" + ");
    const get = el("button", { type: "button", textContent: "MIDI", title: t("midi"), onclick: () => {
      const a = el("a", { href: URL.createObjectURL(new Blob([toMidi(x, what, x.loop?.name || `LOOP ${x.n}`)], { type: "audio/midi" })), download: `muser-loop-${x.n}.mid` });
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
    } });
    get.setAttribute("aria-label", `${t("midi")}: ${x.n}`);
    return row(x.n, names, times(x), x.loop ? x.loop.sounds : x.sounds.map((s) => known.get(s.id)?.id), get, tiny(`${t("songdel")}: ${x.n}`, () => drop1(x)));
  });
  if (device?.free.some((f) => f.n === 1)) rows.unshift(row(1, title(lib.loops[0]), `${t("builtin")} · ${times(lib.loops[0])}`, lib.loops[0].sounds));
  rows.push(...queued.map((id) => lib.loops.find((l) => l.id === id)).map((l) => row("+", title(l), `${t("queued")} · ${times(l)}`, l.sounds, tiny(`${t("out")}: ${l.name}`, () => unplug(l)))));
  $("songlist").replaceChildren(...rows);
}

/* ---- listening ---- */
const audio = new Audio();
let playing = null;
audio.addEventListener("ended", () => { playing = null; drawLibrary(); });
function listen(id) {                          // a sound's, or loop.ID: that one goes round
  const again = playing === id;
  audio.pause();
  playing = again ? null : id;
  audio.loop = id.startsWith("loop.");
  if (playing) { audio.src = `clips/${id.replaceAll("/", ".")}.ogg`; audio.play().catch(() => {}); }
  drawLibrary();
}

/* ---- the FM-1 ---- */
async function midi() {
  if (!navigator.requestMIDIAccess) { say("nomidi"); return null; }
  try { access ||= await navigator.requestMIDIAccess({ sysex: true }); } catch { say("denied"); return null; }
  access.onstatechange = (e) => {
    if (!busy && !device && e.port.type === "output" && e.port.state === "connected" && /FM-1/.test(e.port.name)) setTimeout(() => device || locked(connect), 700);        // its input comes a moment later
    if (!busy && device && e.port.id === device.output.id && e.port.state === "disconnected") { drop(); say("gone"); draw(); }
  };
  return access;
}
function drop() { device?.companion.close(); device = null; }
async function locked(work) {
  if (busy) return;
  busy = true;
  draw();
  // one page at a time: two that read at once take each other's answers, and ask for ever
  try { await navigator.locks.request("fm-1", work); } catch (e) { console.error(e); say(e.code === "silent" ? "gone" : "failed", { why: e.message }); if (e.code === "silent") drop(); }
  busy = false;
  progress(null);
  draw();
}
async function connect() {
  const m = await midi();
  if (!m) return;
  drop();
  $("install").hidden = true;
  say("looking");
  const ours = (await findCompanions(m)).find((f) => f.hello.extras.muser);
  if (!ours) {
    const other = await new Updater(m).findAny();
    if (!other) return say("notfound");
    other.link.close();
    $("install").hidden = false;
    return IS_OTA(other.id) ? say("loader") : say("other_", { id: other.id.text });
  }
  const { muser, tables } = ours.hello.extras;
  if (muser !== lib.engine.muser || tables !== lib.engine.tablesTag) { $("install").hidden = false; return say("old"); }
  const companion = new Companion(ours.input, ours.output, { timeout: 3000 });
  say("reading");
  const file = (await companion.files()).find((f) => f.name === "sounds.bank");
  const bytes = file.size ? await companion.read(file.index, (at, all) => progress(at / all * 100)) : new Uint8Array();
  const bank = parse(bytes);
  const good = bank && bank.layout === lib.engine.layout ? bank : { sounds: [], tables: new Map() };
  device = { companion, output: ours.output, index: file.index, ...good };
  await readSongs();
  for (const [id, b] of good.tables) if (!sizes.has(id)) sizes.set(id, b.length);
  if (good.sounds.length) {
    const mine = known(saved("wanted", [])), edited = store.get("edited") && mine.length && ids(mine) !== ids(good.sounds);
    wanted = edited ? mine : inDevice();
    keep(edited);
    return say(edited ? "edited" : "ready", { n: good.sounds.length });
  }
  const last = known(saved("wanted", []));
  wanted = last.length ? last : starter();
  say(last.length ? "kept" : "fresh");
}
async function piece(path, crc) {
  const r = await fetch(path);
  const b = new Uint8Array(await r.arrayBuffer());
  if (!r.ok || crc32(b) !== crc) throw new Error(`${path}: ${r.ok ? "damaged" : r.status}`);
  return b;
}
async function sync() {
  const d = changes();
  if (d.add || d.del || d.upd || d.moved) await syncSounds();
  const to = queued.map((id, i) => [lib.loops.find((l) => l.id === id), device.free[i]]);
  for (const [l, place] of to) {
    say("sending");
    await device.companion.write(place.index, l.data);
    queue(queued.filter((id) => id !== l.id));
  }
  await readSongs();
  if (to.length) say("sentloops", { n: to.map(([, place]) => place.n).join(lang === "zh" ? "、" : ", ") });
}
async function syncSounds() {
  say("fetching");
  const sounds = await Promise.all(wanted.map((s) => s.bytes || piece(`sounds/${s.id.replaceAll("/", ".")}`, byId.get(s.id).crc)));
  const tables = new Map(device.tables);
  await Promise.all(weigh(wanted).tables.filter((id) => !tables.has(id)).map(async (id) => tables.set(id, await piece(`tables/${id.toString(16).padStart(8, "0")}`, lib.tables[id].crc))));
  const bank = compose(lib.engine.layout, sounds, tables, own);
  say("sending");
  progress(0);
  await device.companion.write(device.index, bank, (at, all) => progress(at / all * 100));
  Object.assign(device, parse(bank));
  keep(false);
  say("sent");
}
async function install() {
  const d = $("confirm");
  d.returnValue = "no";
  d.showModal();
  await new Promise((done) => d.addEventListener("close", done, { once: true }));
  if (d.returnValue !== "go") return;
  await locked(async () => {
    const m = await midi();
    if (!m) return;
    drop();
    say("fetching");
    const r = await fetch(lib.engine.package);
    if (!r.ok) throw new Error(`${lib.engine.package}: ${r.status}`);
    const raw = new Uint8Array(await r.arrayBuffer()), image = logicalImage(raw), product = productOf(raw), up = new Updater(m);
    checkUfw(image);
    const step = (what, served, bytes, pct) => {
      if (what === "verify") say("verify");
      if (what === "loader") say("loading");
      if (what === "write") { say("write"); progress(pct ?? Math.min(99, bytes / (2 * image.length) * 100)); }
      if (what === "reboot") { say("reboot"); progress(100); }
    };
    progress(0);
    try {
      const waiting = await up.find(IS_OTA);
      waiting?.link.close();
      if (!waiting) await up.install(image, product, step, await sha256hex(raw));
      else if (!(await up.resume(image, step, product))) return say("retry");
    } catch (e) {
      console.error(e);
      $("install").hidden = false;
      return e.code === "notfound" ? say("notfound") : ["lost", "stopped", "noloader"].includes(e.code) ? say("retry") : say("failed", { why: e.message });
    }
    $("install").hidden = true;
    say("installed");
    await connect();
  });
}

/* ---- */
function drawKeys() {
  $("keylist").replaceChildren(...KEYS[lang].map(([head, rows]) => el("section", {}, el("h3", {}, head), el("table", { className: rows[0].length > 2 ? "pages" : "" }, ...rows.map(([first, ...rest]) =>
    el("tr", {}, el("th", { scope: "row" }, first), ...rest.map((x) => el("td", {}, x))))))));
}
function speak() {
  drawKeys();
  document.documentElement.lang = lang === "zh" ? "zh-CN" : "en";
  for (const e of document.querySelectorAll("[data-t]")) e.textContent = t(e.dataset.t);
  $("lang").textContent = t("other");
  $("setname").placeholder = t("setname");
  $("setname").setAttribute("aria-label", t("setname"));
  $("setlist").setAttribute("aria-label", t("sets"));
  say(...said);
  draw();
}
lib = await (await fetch("library.json")).json();
own = new Set(lib.engine.tables);
sizes = new Map(Object.entries(lib.tables).map(([id, x]) => [Number(id), x.bytes]));
byId = new Map(lib.sounds.map((s) => [s.id, s]));
for (const l of lib.loops) {
  l.data = Uint8Array.from(atob(l.song), (c) => c.charCodeAt(0));
  const song = parseSong(l.data), kinds = new Map(l.sounds.map((id, i) => [id && idOf(id), ["drum", "bass", "pad"][i]]));
  Object.assign(l, { bars: song.bars, tempo: song.tempo, parts: song.sounds.map((s) => ({ notes: s.notes, kind: kinds.get(s.id) })) });
}
queued = saved("loops", []).filter((id) => lib.loops.some((l) => l.id === id));
if (!navigator.requestMIDIAccess) said = ["nomidi"];
$("lang").onclick = () => { lang = lang === "zh" ? "en" : "zh"; store.set("lang", lang); speak(); };
$("find").oninput = () => { shown = PAGE; drawLibrary(); };
for (const [id, to] of [["tabsounds", "sounds"], ["tabloops", "loops"]]) $(id).onclick = () => { tab = to; $("find").value = ""; shown = PAGE; drawLibrary(); };
$("more").onclick = () => { shown += PAGE; drawLibrary(); };
$("setform").onsubmit = saveSet;
$("setname").oninput = drawSets;
$("clear").onclick = () => change([]);
$("connect").onclick = () => locked(connect);
$("install").onclick = $("again").onclick = install;
$("sync").onclick = () => locked(sync);
$("keysopen").onclick = $("keysmore").onclick = () => $("keys").showModal();
$("keys").onclick = (e) => { if (e.target === $("keys")) $("keys").close(); };        // beside it
$("songsread").onclick = () => locked(readSongs);
addEventListener("beforeunload", (e) => { if (busy) e.preventDefault(); });
wanted = known(saved("wanted", []));           // what was chosen last, before an FM-1 is there
speak();
// allowed before: what is in the FM-1 is read without a click, now and when it is plugged in later
const allowed = async () => (await Promise.all(["midi", "midi-sysex"].map((name) => navigator.permissions.query(name === "midi" ? { name } : { name: "midi", sysex: true }).then((p) => p.state === "granted", () => false)))).every(Boolean);
if (navigator.requestMIDIAccess && await allowed()) {
  await locked(connect);
  if (said[0] === "notfound") { say("idle"); draw(); }          // nobody asked
}
