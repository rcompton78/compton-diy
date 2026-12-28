// Checks the Wi-Fi setup page (components/captive_portal/index.html): its logic
// block runs here in Node, its markup is checked as text, and the rest of its
// script runs against a fake page and frame.
const assert = require("assert/strict");
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const page = fs.readFileSync(path.resolve(__dirname, "../components/captive_portal/index.html"), "utf8");
const logic = page.match(/<script id="logic">([\s\S]*?)<\/script>/)[1];
const context = vm.createContext({ TextEncoder });
vm.runInContext(logic, context);
const { uniqueNetworks, signalBars, inputError, resultView } = context;
const network = (ssid, rssi, lock) => ({ ssid, rssi, lock });
const plain = (value) => JSON.parse(JSON.stringify(value));

function testNetworksAreListedOnce() {
  const networks = plain(uniqueNetworks([
    network("Home", -80, 1),
    network("Cafe", -60, 0),
    network("Home", -45, 1),
    network("", -30, 0),
    network("Cafe", -70, 1),
  ]));
  assert.deepEqual(networks, [
    network("Home", -45, true),
    network("Cafe", -60, true),
  ]);
}

function testNamesAreKeptExactly() {
  const names = [' lead', "trail ", 'Bob\'s "Net"', "<b>&amp;", "🏡", "__proto__"];
  assert.deepEqual(plain(uniqueNetworks(names.map((ssid) => ({ ssid, rssi: -50, lock: 1 })))).map((n) => n.ssid), names);
}

function testSignalBars() {
  assert.deepEqual([-40, -60, -61, -70, -80, -81, -95].map(signalBars), [4, 4, 3, 3, 2, 1, 1]);
}

function testInputErrors() {
  const error = (...input) => {
    const problem = inputError(...input);
    return problem ? `${problem.field}: ${problem.text}` : "";
  };
  assert.equal(error("Home", "12345678", true), "");
  assert.equal(error("Home", "", false), "");
  assert.match(error("", "12345678", false), /^ssid: .*name/);
  assert.match(error("Home", "", true), /^psk: .*password/);
  assert.match(error("Home", "1234567", true), /^psk: .*too short/);
  assert.equal(error("Home", "x".repeat(63), true), "");
  assert.match(error("Home", "x".repeat(64), true), /^psk: .*too long/);
  // 64 characters are only valid as a hex key.
  assert.equal(error("Home", "aF".repeat(32), true), "");
  // Limits are in bytes: an emoji is four.
  assert.equal(error("🏡".repeat(8), "12345678", true), "");
  assert.match(error("🏡".repeat(8) + "x", "12345678", true), /^ssid: .*too long/);
}

function testResultViews() {
  assert.equal(resultView("connecting", 0, 0, 1000), "connecting");
  assert.equal(resultView("connecting", 0, 0, 120000), "failed");
  assert.equal(resultView("connected", 0, 0, 500000), "connected");
  assert.equal(resultView("wrong_password", 0, 0, 1000), "wrong");
  assert.equal(resultView("not_found", 0, 0, 1000), "notFound");
  assert.equal(resultView("failed", 0, 0, 1000), "failed");
  // A missed answer or two changes nothing; the hotspot can pause while it changes channel.
  assert.equal(resultView(null, 9, 9000, 9000), "");
  assert.equal(resultView(null, 2, 60000, 60000), "");
  assert.equal(resultView(null, 3, 10000, 10000), "lost");
}

function testPageMarkup() {
  const placeholders = new Set(page.match(/\{\{\w+\}\}/g));
  assert.deepEqual([...placeholders].sort(), ["{{device}}", "{{screen}}"]);
  // HTML escaping would show up as text in a script.
  for (const script of page.match(/<script[\s\S]*?<\/script>/g)) assert.doesNotMatch(script, /\{\{/);
  assert.doesNotMatch(page, /https?:\/\/(?!www\.w3\.org)/, "the page must work with no internet");
  assert.doesNotMatch(page, /user-scalable|maximum-scale/, "zooming must stay allowed");
  assert.doesNotMatch(page, /type="?file|\/update/, "no firmware upload on this page");
  assert.doesNotMatch(page.replace(/<script[\s\S]*?<\/script>/g, ""), /SSID|MAC address/);
  assert.match(page, /<input id="show" type="checkbox" checked>/);
  for (const id of ["ssid", "psk"]) {
    const input = page.match(new RegExp(`<input id="${id}"[^>]*>`))[0];
    for (const attribute of ['type="text"', 'autocapitalize="none"', 'autocorrect="off"', 'spellcheck="false"']) {
      assert.ok(input.includes(attribute), `${id} needs ${attribute}`);
    }
  }
}

// A page and a frame just real enough to run the rest of the script.
function openPage(frame) {
  const ids = {}, all = [], timers = [];
  let now = 0, focused = null;
  const element = (tag, attributes = "") => {
    const attribute = (name) => (attributes.match(new RegExp(`\\b${name}="([^"]*)"`)) || [])[1];
    const el = {
      tag, className: attribute("class") || "", hidden: /\bhidden\b/.test(attributes), type: attribute("type"),
      value: "", textContent: "", innerHTML: "", children: [], attributes: {},
      setAttribute(name, value) { this.attributes[name] = value; },
      removeAttribute(name) { delete this.attributes[name]; },
      appendChild(child) { this.children.push(child); },
      querySelector: () => element("h1"),
      focus() { focused = this; }, blur() {},
    };
    if (attribute("id")) ids[attribute("id")] = el;
    all.push(el);
    return el;
  };
  const markup = page.slice(page.indexOf("<main"), page.indexOf("<script"));
  for (const [, tag, attributes] of markup.matchAll(/<(\w+)([^>]*)>/g)) element(tag, attributes);
  const context = vm.createContext({
    TextEncoder, URLSearchParams, AbortController, clearTimeout() {},
    Date: { now: () => now },
    // The request timeout never fires here: a lost request is a rejected fetch.
    setTimeout(fn, delay) { if (delay !== 4000) timers.push({ at: now + delay, fn }); },
    window: { scrollTo() {} },
    fetch: async (url, options) => ({ json: async () => frame(url, options.body) }),
    document: {
      getElementById: (id) => ids[id],
      createElement: (tag) => element(tag),
      querySelector: () => ({ dataset: { device: "kid's frame" } }),
      querySelectorAll: (selector) => all.filter((el) => el.className.split(" ").includes(selector.slice(1))),
    },
  });
  for (const [, script] of page.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)) vm.runInContext(script, context);
  const settle = () => new Promise((resolve) => setImmediate(resolve));
  return {
    $: (id) => ids[id],
    row: (name) => ids.networks.children.find((button) => button.children[0].textContent === name),
    focused: () => focused,
    view: () => ["list", "details", "connecting", "connected", "notFound", "failed", "lost"].filter((id) => !ids[id].hidden).join(),
    settle,
    async submit() { ids.details.onsubmit({ preventDefault() {} }); await settle(); },
    async wait(ms) {
      for (const end = now + ms; ;) {
        await settle();
        timers.sort((a, b) => a.at - b.at);
        if (!timers.length || timers[0].at > end) { now = end; return; }
        const timer = timers.shift();
        now = Math.max(now, timer.at);
        timer.fn();
      }
    },
    sleep(ms) { now += ms; },
  };
}

const attemptFor = (ssid, id) => ({ id, ssid, lock: 1 });

function fakeFrame() {
  const frame = {
    networks: [network("Home", -50, 1), network("Cafe", -60, 0)], state: "idle", ...attemptFor("", 0),
    down: false, saves: 0, loseReply: false, loseSave: false,
    answer(url, body) {
      if (frame.down) throw new Error("no answer");
      if (url === "/config.json") return { hotspot: "frame-hotspot", networks: frame.networks };
      if (url === "/wifistatus") return { state: frame.state, id: frame.id, ssid: frame.ssid, lock: frame.lock };
      assert.equal(url, "/wifisave");
      if (frame.loseSave) throw new Error("lost");
      frame.saves++;
      Object.assign(frame, { state: "connecting", id: Number(body.get("id")), ssid: body.get("ssid"), lock: body.get("psk") ? 1 : 0 });
      if (frame.loseReply) throw new Error("lost");
      return { ok: true };
    },
  };
  return frame;
}

async function submitted(frame, name = "Home") {
  const phone = openPage(frame.answer);
  await phone.wait(100);
  phone.row(name).onclick();
  if (name === "Home") phone.$("psk").value = "correct horse";
  await phone.submit();
  return phone;
}

async function testLateSuccessAfterWrongPassword() {
  const frame = fakeFrame(), phone = await submitted(frame);
  assert.equal(phone.view(), "connecting");
  frame.state = "wrong_password";
  await phone.wait(2000);
  assert.equal(phone.view(), "details");
  assert.match(phone.$("detailsTitle").textContent, /didn’t work/);
  assert.equal(phone.$("psk").value, "correct horse");
  // Losing contact doesn't interrupt the typing, but success is shown.
  frame.down = true;
  await phone.wait(20000);
  assert.equal(phone.view(), "details");
  frame.down = false;
  frame.state = "connected";
  await phone.wait(2000);
  assert.equal(phone.view(), "connected");
}

async function testLostSaveReply() {
  let frame = fakeFrame();
  frame.loseReply = true;
  let phone = await submitted(frame);
  await phone.wait(2000);
  assert.equal(phone.view(), "connecting");
  frame.state = "connected";
  await phone.wait(2000);
  assert.equal(phone.view(), "connected");

  frame = fakeFrame();
  frame.loseSave = true;
  phone = await submitted(frame);
  await phone.wait(100);
  assert.equal(phone.view(), "details");
  assert.equal(phone.$("error").textContent, "The kid's frame didn’t get that. Please try again.");
  frame.loseSave = false;
  await phone.submit();
  assert.equal(phone.view(), "connecting");
  assert.equal(frame.saves, 1);
}

async function testLostContact() {
  const frame = fakeFrame(), phone = await submitted(frame);
  await phone.wait(1000);
  // One miss after the phone has slept proves nothing.
  frame.down = true;
  phone.sleep(60000);
  await phone.wait(1000);
  assert.equal(phone.view(), "connecting");
  await phone.wait(3000);
  assert.equal(phone.view(), "lost");
  assert.equal(phone.$("lostWhy").hidden, false);
  frame.down = false;
  await phone.wait(2000);
  assert.equal(phone.view(), "connecting");

  // Nothing says the details arrived, so the page doesn't say it probably worked.
  const other = fakeFrame(), unsure = openPage(other.answer);
  await unsure.wait(100);
  unsure.row("Cafe").onclick();
  other.down = true;
  await unsure.submit();
  await unsure.wait(15000);
  assert.equal(unsure.view(), "lost");
  assert.equal(unsure.$("lostWhy").hidden, true);
}

async function testReopenedPageResumes() {
  const frame = Object.assign(fakeFrame(), attemptFor("Home", 7), { state: "wrong_password" });
  const phone = openPage(frame.answer);
  await phone.wait(100);
  assert.equal(phone.view(), "details");
  assert.match(phone.$("detailsTitle").textContent, /didn’t work/);
  assert.equal(phone.$("chosenName").textContent, "Home");
}

async function testOpenNetworkNeverBlamesThePassword() {
  const frame = fakeFrame(), phone = await submitted(frame, "Cafe");
  assert.equal(frame.lock, 0);
  frame.state = "wrong_password";
  await phone.wait(2000);
  assert.equal(phone.view(), "failed");
  assert.equal(phone.$("checkPassword").textContent, "");
}

async function testTypedNameWithoutItsPassword() {
  const frame = fakeFrame();
  let phone = openPage(frame.answer);
  await phone.wait(100);
  phone.$("other").onclick();
  phone.$("ssid").value = "Hidden";
  await phone.submit();
  frame.state = "failed";
  await phone.wait(2000);
  assert.equal(phone.view(), "failed");
  assert.match(phone.$("checkPassword").textContent, /has a password/);
  // Reopened, the form still offers the password box.
  phone = openPage(frame.answer);
  await phone.wait(100);
  assert.equal(phone.view(), "failed");
  assert.equal(phone.$("typed").hidden || phone.$("secret").hidden, false);
  assert.equal(phone.$("ssid").value, "Hidden");
}

async function testLostContactAfterAFailure() {
  const frame = fakeFrame(), phone = await submitted(frame);
  frame.state = "not_found";
  await phone.wait(2000);
  assert.equal(phone.view(), "notFound");
  frame.down = true;
  await phone.wait(15000);
  assert.equal(phone.view(), "lost");
  assert.equal(phone.$("lostWhy").hidden, true);
}

async function testAnotherPageSendsNewerDetails() {
  const frame = fakeFrame(), phone = await submitted(frame);
  await phone.wait(2000);
  Object.assign(frame, attemptFor("Other", 5));
  await phone.wait(2000);
  assert.equal(phone.view(), "connecting");
  assert.equal(phone.$("chosenName").textContent, "Other");
  frame.state = "connected";
  await phone.wait(2000);
  assert.equal(phone.view(), "connected");
}

async function testLockFoundLater() {
  const frame = fakeFrame(), phone = openPage(frame.answer);
  await phone.wait(100);
  frame.networks = [network("Cafe", -40, 1)];
  await phone.wait(4000);
  assert.equal(phone.$("networks").children.length, 2);
  phone.row("Cafe").onclick();
  assert.equal(phone.$("secret").hidden, false);
}

async function testNothingFound() {
  const frame = fakeFrame();
  frame.networks = [];
  const phone = openPage(frame.answer);
  await phone.wait(10000);
  assert.equal(phone.$("listHint").textContent, "");
  await phone.wait(15000);
  assert.match(phone.$("listHint").textContent, /No Wi‑Fi found yet/);
}

async function testFormKeepsTypingAndMarksErrors() {
  const frame = fakeFrame(), phone = openPage(frame.answer);
  await phone.wait(100);
  phone.$("other").onclick();
  await phone.submit();
  assert.equal(phone.focused(), phone.$("ssid"));
  assert.equal(phone.$("ssid").attributes["aria-invalid"], "true");
  phone.$("ssid").value = "Hidden";
  phone.$("psk").value = "correct horse";
  phone.$("back").onclick();
  phone.$("other").onclick();
  assert.equal(phone.$("psk").value, "correct horse");
  // Nothing else can be started while a save is on its way.
  phone.$("details").onsubmit({ preventDefault() {} });
  phone.$("details").onsubmit({ preventDefault() {} });
  phone.$("back").onclick();
  assert.equal(phone.view(), "details");
  await phone.settle();
  assert.equal(frame.saves, 1);
  assert.equal(phone.view(), "connecting");
  phone.$("other").onclick();
  phone.row("Home").onclick();
  assert.equal(phone.$("psk").value, "");
}

function testFirmwareContract() {
  const source = (name) => fs.readFileSync(path.resolve(__dirname, "../components/captive_portal", name), "utf8");
  const helpers = source("portal_helpers.h"), cpp = source("captive_portal.cpp");
  const states = helpers.match(/const char \*state\(\) const \{([\s\S]*?)\n  \}/)[1].match(/"\w+"/g).sort();
  assert.deepEqual(page.match(/STATES = \[(.*?)\]/)[1].split(", ").sort(), states);
  // The portal must be ahead of web_server, so it registers in setup().
  const setup = cpp.match(/void CaptivePortal::setup\(\) \{([\s\S]*?)\n\}/)[1];
  assert.match(setup, /add_handler_without_auth\(this\)/);
  assert.equal(cpp.match(/add_handler/g).length, 1);
  for (const call of cpp.match(/ESP_LOG\w+\([\s\S]*?\);/g)) assert.doesNotMatch(call, /\bpassword\b/, "never log the password");
}

testNetworksAreListedOnce();
testNamesAreKeptExactly();
testSignalBars();
testInputErrors();
testResultViews();
testPageMarkup();
testFirmwareContract();
(async () => {
  await testLateSuccessAfterWrongPassword();
  await testLostSaveReply();
  await testLostContact();
  await testReopenedPageResumes();
  await testOpenNetworkNeverBlamesThePassword();
  await testTypedNameWithoutItsPassword();
  await testLostContactAfterAFailure();
  await testAnotherPageSendsNewerDetails();
  await testLockFoundLater();
  await testNothingFound();
  await testFormKeepsTypingAndMarksErrors();
  console.log("captive portal page tests passed");
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
