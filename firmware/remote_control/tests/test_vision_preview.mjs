import assert from "node:assert/strict";
import fs from "node:fs";
import vm from "node:vm";
const folder = new URL("../esp32/RemoteControl/", import.meta.url);
const script = fs.readFileSync(new URL("vision-preview.js", folder), "utf8");
const html = fs.readFileSync(new URL("index.html", folder), "utf8");
const backend = fs.readFileSync(new URL("vision_support.h", folder), "utf8");
assert.doesNotMatch(html, /id="visionEnable"|id="visionReset"/);
assert.doesNotMatch(backend, /stopAll|sendFrame|rc_visual_stop/);
assert.match(backend, /reply\(410,/);
const elements = new Map();
for (const id of ["cameraImage", "visionInfo", "visionResult"]) elements.set(id, {
  hidden: false, attributes: {}, textContent: "",
  getAttribute(key) {return this.attributes[key] ?? null;},
  setAttribute(key, value) {this.attributes[key] = value;}
});
const image = elements.get("cameraImage"), result = elements.get("visionResult");
image.setAttribute("data-preview-id", "1");
let state = {available: true, local_preview: true, local_camera: 1, camera: 2, detected: true, fresh: true,
  exact: true, ambiguous: false, centered: false, streak: 1, required_frames: 2,
  center_x: 80, frame_center_x: 80, reference_x: 80, error_px: 0, band_permille: 50};
let now = 0, fail = false, poll;
const requests = [];
vm.runInNewContext(script, {
  document: {hidden: false, getElementById(id) {return elements.get(id);}},
  performance: {now: () => now}, AbortSignal,
  setInterval(fn) {poll = fn;},
  async fetch(path, options) {
    requests.push({path, options});
    if (fail) throw Error("offline");
    return {ok: true, async json() {return {...state};}};
  }
});
const settle = () => new Promise(resolve => setImmediate(resolve));
await settle();
assert.equal(result.getAttribute("data-aligned"), "false");
assert.match(result.textContent, /1\/2/);
state.centered = true; state.streak = 2; await poll();
assert.equal(result.getAttribute("data-aligned"), "true");
assert.match(result.textContent, /仅提示/);
assert.match(elements.get("visionInfo").textContent, /±5%/);
for (const fields of [{fresh: false}, {exact: false}, {ambiguous: true}, {local_camera: 0}, {camera: 1}]) {
  const previous = {...state}; Object.assign(state, fields); await poll();
  assert.equal(result.getAttribute("data-aligned"), "false"); state = previous;
}
image.hidden = true; await poll(); assert.equal(result.getAttribute("data-aligned"), "false");
image.hidden = false; await poll(); assert.equal(result.getAttribute("data-aligned"), "true");
// Front detection is observational even if stale alignment fields remain true.
const workState = {...state};
image.setAttribute("data-preview-id", "0");
Object.assign(state, {camera: 1, local_camera: 0, detected: true, centered: true});
await poll(); assert.equal(result.getAttribute("data-aligned"), "false");
assert.match(result.textContent, /前相机.*已识别/);
assert.match(elements.get("visionInfo").textContent, /不显示中线/);
state.detected = false; await poll(); assert.match(result.textContent, /未找到/);
state.ambiguous = true; await poll(); assert.match(result.textContent, /多个候选/);
state.ambiguous = false; state.camera = 2; state.detected = true;
await poll(); assert.match(result.textContent, /等待所选/);
image.hidden = true; state.camera = 1; await poll(); assert.match(result.textContent, /等待所选/);
image.hidden = false;
state = workState; image.setAttribute("data-preview-id", "1");
await poll(); assert.equal(result.getAttribute("data-aligned"), "true");
fail = true; now = 1900; await poll();
assert.equal(result.getAttribute("data-aligned"), "false"); assert.match(result.textContent, /过期/);
assert.ok(requests.every(r => r.path === "/api/vision/status" && (!r.options.method || r.options.method === "GET")));
console.log("PASS vision preview: front detection without alignment, camera-switch/hidden/stale gating, work +/-5% two-frame alignment, read-only requests");
