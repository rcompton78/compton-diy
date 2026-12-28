// Checks the Wi-Fi setup page (components/captive_portal/index.html): its logic
// block runs here in Node, and its markup is checked as text.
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
  assert.equal(inputError("Home", "12345678", true), "");
  assert.equal(inputError("Home", "", false), "");
  assert.match(inputError("", "12345678", false), /name/);
  assert.match(inputError("Home", "", true), /password/);
  assert.match(inputError("Home", "1234567", true), /too short/);
  assert.match(inputError("Home", "x".repeat(65), true), /too long/);
  // Limits are in bytes: an emoji is four.
  assert.equal(inputError("🏡".repeat(8), "12345678", true), "");
  assert.match(inputError("🏡".repeat(8) + "x", "12345678", true), /too long/);
}

function testResultViews() {
  assert.equal(resultView("connecting", 0, 1000), "connecting");
  assert.equal(resultView("connecting", 0, 120000), "failed");
  assert.equal(resultView("connected", 0, 500000), "connected");
  assert.equal(resultView("wrong_password", 0, 1000), "wrong");
  assert.equal(resultView("not_found", 0, 1000), "notFound");
  assert.equal(resultView("failed", 0, 1000), "failed");
  assert.equal(resultView("idle", 0, 1000), "failed");
  // A missed answer or two changes nothing; the hotspot can pause while it changes channel.
  assert.equal(resultView(null, 9000, 9000), "");
  assert.equal(resultView(null, 10000, 10000), "lost");
}

function testPageMarkup() {
  const placeholders = new Set(page.match(/\{\{\w+\}\}/g));
  assert.deepEqual([...placeholders].sort(), ["{{device}}", "{{screen}}"]);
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

testNetworksAreListedOnce();
testNamesAreKeptExactly();
testSignalBars();
testInputErrors();
testResultViews();
testPageMarkup();
console.log("captive portal page tests passed");
