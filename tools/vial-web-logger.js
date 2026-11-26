// Paste into the DevTools console on https://vial.rocks BEFORE clicking "Start Vial".
// Afterwards run:  copy(__iklog.join('\n'))   (copies the log to the clipboard)
(() => {
  window.__iklog = [];
  const L = (...a) => { window.__iklog.push(a.join(' ')); };
  const hex = (b) => Array.from(new Uint8Array(b.buffer ? b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength) : b)).slice(0, 16).map(x => x.toString(16).padStart(2, '0')).join(' ');
  const up = (d) => d.collections.map(c => c.usagePage.toString(16) + ':' + c.usage.toString(16)).join('/');
  const P = HIDDevice.prototype, h = navigator.hid;
  const send = P.sendReport, open = P.open, rd = h.requestDevice.bind(h), gd = h.getDevices.bind(h);
  P.sendReport = function (id, data) { L('send', up(this), 'id', id, hex(data)); return send.call(this, id, data).catch(e => { L('sendReport error', e && e.message); throw e; }); };
  P.open = function () { L('open', up(this)); this.addEventListener('inputreport', ev => L('recv', up(this), 'id', ev.reportId, hex(ev.data))); return open.call(this); };
  h.requestDevice = (o) => { L('requestDevice', JSON.stringify(o)); return rd(o).then(d => { L('-> chosen', d.map(up).join(' | ')); return d; }); };
  h.getDevices = () => gd().then(d => { L('getDevices ->', d.map(up).join(' | ')); return d; });
  window.alert = (m) => L('ALERT', m);
  window.addEventListener('error', e => L('window error', e.message));
  return 'logger installed';
})();
