import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const folder = new URL('../esp32/RemoteControl/', import.meta.url);
const html = fs.readFileSync(new URL('index.html', folder), 'utf8');
const script = fs.readFileSync(new URL('camera-preview.js', folder), 'utf8');
assert.match(html, /<script src="\/camera-preview\.js" defer>/);

const elements = new Map();
for (const id of ['cameraFront', 'cameraWork', 'cameraPause', 'cameraImage', 'cameraPlaceholder', 'cameraMessage']) {
  assert.ok(html.includes('id="' + id + '"'));
  elements.set(id, {
    hidden: id === 'cameraImage',
    attributes: {},
    setAttribute(key, value) { this.attributes[key] = value; },
    removeAttribute(key) { delete this[key]; },
  });
}
const front = elements.get('cameraFront');
const work = elements.get('cameraWork');
const pause = elements.get('cameraPause');
const image = elements.get('cameraImage');
const message = elements.get('cameraMessage');
const placeholder = elements.get('cameraPlaceholder');
const pending = [];
const browserListeners = {};
const documentListeners = {};
const revoked = [];
const timers = new Map();
let now = 0;
let number = 0;
const mockedDocument = {
  hidden: false,
  getElementById(id) { return elements.get(id); },
  addEventListener(event, callback) { documentListeners[event] = callback; },
};
class BrowserURL extends URL {
  static createObjectURL(blob) { return 'blob:' + blob.data; }
  static revokeObjectURL(url) { revoked.push(url); }
}
class FakeImage {
  naturalWidth = 160;
  naturalHeight = 120;
  async decode() { }
}
const settle = () => new Promise(resolve => setImmediate(resolve));

vm.runInNewContext(script, {
  document: mockedDocument,
  window: {addEventListener(event, callback) { browserListeners[event] = callback; }},
  location: {href: 'http://192.168.4.1/'},
  performance: {now: () => now},
  URL: BrowserURL,
  AbortController,
  AbortSignal,
  Image: FakeImage,
  setTimeout(cb, ms) { timers.set(++number, {cb, time: now + ms}); return number; },
  clearTimeout(id) { timers.delete(id); },
  fetch(url, options) {
    return new Promise(resolve => pending.push({
      url: String(url),
      options,
      reply({status = 200, data, seq = '7', age = '15'} = {}) {
        resolve({
          ok: status >= 200 && status < 300,
          status,
          headers: new Headers({'X-Frame-Seq': seq, 'X-Frame-Age-Ms': age}),
          body: {async cancel() {}},
          async json() { return data; },
          async blob() { return {data}; },
        });
      },
    }));
  },
});

async function advance(ms) {
  const end = now + ms;
  for (;;) {
    const entry = [...timers].sort((a, b) => a[1].time - b[1].time)[0];
    if (!entry || entry[1].time > end) break;
    const [id, timer] = entry;
    timers.delete(id);
    now = timer.time;
    timer.cb();
    await settle();
  }
  now = end;
}

const frameAt = (index, camera, lease = 123) => {
  const req = pending[index];
  const url=new URL(req.url);
  if(index===5)assert.equal(url.searchParams.get('after'),'7');
  if(index===4)assert.equal(url.searchParams.has('after'),false);
  url.searchParams.delete('after');
  assert.equal(url.href, 'http://192.168.4.1:81/camera.jpg?id=' + camera + '&lease=' + lease);
  return req;
};
assert.equal(pending.length, 0, 'loading the control homepage does not start a camera');

const started = front.onclick();
assert.equal(pending[0].url, '/api/camera/select?preview=1&format=0&id=0');
assert.equal(pending[0].options.method, 'POST');
assert.equal(work.disabled, true, 'selection requests are serialized');
await work.onclick();
assert.equal(pending.length, 1);
pending[0].reply({status: 202, data: {lease: 123, rotate_degrees: 180, swap_rb: true}});
await started;
frameAt(1, 0).reply({data: 'front'});
await settle();
assert.equal(image.src, 'blob:front');
assert.equal(image.hidden, false);
assert.equal(front.attributes['aria-pressed'], 'true');
assert.equal(image.attributes['data-rotation'], '180');
assert.equal(image.attributes['data-channel-order'], 'swap-rb');
assert.match(message.textContent, /前相机.*160×120/);

await advance(300);
const old = frameAt(2, 0);
const switched = work.onclick();
assert.equal(image.hidden, true, 'old image disappears before the source changes');
assert.equal(old.options.signal.aborted, true);
assert.ok(revoked.includes('blob:front'));
assert.equal(pending[3].url, '/api/camera/select?preview=1&format=0&id=1&lease=123');
pending[3].reply({status: 202, data: {lease: 123, rotate_degrees: 180, swap_rb: true}});
await switched;
old.reply({data: 'old-front'});
await settle();
assert.equal(image.hidden, true, 'late old request cannot publish a frame');
frameAt(4, 1).reply({data: 'work', seq: '7'});
await settle();
assert.equal(image.src, 'blob:work', 'source change allows independent frame numbers');
assert.equal(work.attributes['aria-pressed'], 'true');
assert.equal(image.attributes['data-rotation'], '180');
assert.equal(image.attributes['data-channel-order'], 'swap-rb');

await advance(300);
frameAt(5, 1).reply({status: 503});
await settle();
assert.match(message.textContent, /上一帧/);
await advance(1686);
assert.equal(image.hidden, false);
assert.equal(image.src, 'blob:work');
assert.equal(image.attributes['data-held'], 'true');
frameAt(6, 1).reply({data:'old',seq:'6'});
await settle();
assert.equal(image.src,'blob:work');
await advance(300);
frameAt(7, 1).reply({status:204});
await settle();
assert.equal(image.attributes['data-held'],'true');
assert.equal(image.src,'blob:work');
await advance(300);
frameAt(8, 1).reply({data:'new',seq:'8'});
await settle();
assert.equal(image.src,'blob:new');
assert.equal(image.attributes['data-held'],'false');
assert.ok(revoked.includes('blob:work'));
await advance(300);

mockedDocument.hidden = true;
documentListeners.visibilitychange();
assert.equal(pending.at(-1).options.signal.aborted, true);
const hiddenCount = pending.length;
await advance(5000);
assert.equal(pending.length, hiddenCount, 'background tab does not renew the camera lease');
mockedDocument.hidden = false;
documentListeners.visibilitychange();
frameAt(hiddenCount, 1).reply({status: 409});
await settle();
assert.match(message.textContent, /重新选择/);
assert.equal(pause.disabled, true);

const restarted = front.onclick();
assert.equal(pending.at(-1).url, '/api/camera/select?preview=1&format=0&id=0');
pending.at(-1).reply({status: 202, data: {lease: 246}});
await restarted;
assert.equal(image.attributes['data-rotation'], '0', 'unknown/other camera sources keep native presentation');
assert.equal(image.attributes['data-channel-order'], 'native');
frameAt(pending.length - 1, 0, 246).reply({data: 'front-again'});
await settle();
const stopped = pause.onclick();
assert.equal(pending.at(-1).url, '/api/camera/stop?preview=1&lease=246');
assert.equal(image.hidden, true);
pending.at(-1).reply({status: 202, data: {result: 'stopped'}});
await stopped;
assert.equal(pause.disabled, true);
const stoppedCount = pending.length;
await advance(5000);
assert.equal(pending.length, stoppedCount);
assert.ok(pending.every(req => !req.url.includes('/api/drive') && !req.url.includes('/api/arm')));
assert.ok(browserListeners.pagehide, 'leaving the page aborts polling');
const forbiddenStart = work.onclick();
pending.at(-1).reply({status: 202, data: {lease: 789}});
await forbiddenStart;
frameAt(pending.length - 1, 1, 789).reply({status: 403});
await settle();
assert.match(message.textContent, /HTTP 403/, 'access rejection is not hidden as waiting for frames');
assert.equal(image.hidden, true);
console.log('PASS LAN camera homepage: explicit selection, stale/late frames, switch, background lease, stop');
