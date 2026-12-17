/* ===== Prism на веб-странице: <script type="text/prism"> ===== */
/* Мост JS <-> Prism: любой JS-объект доступен как HostObj; элементы получают короткие имена (text, html, class, query, on_click…) */
const PrismWeb = (() => {
  const SUGAR_GET = { text: 'textContent', html: 'innerHTML', class: 'className', tag: 'localName' };
  const SUGAR_METH = {
    query: (o, a) => o.querySelector(a[0]), query_all: (o, a) => Array.from(o.querySelectorAll(a[0])),
    add_class: (o, a) => o.classList.add(a[0]), remove_class: (o, a) => o.classList.remove(a[0]),
    toggle_class: (o, a) => o.classList.toggle(a[0], ...(a.length > 1 ? [!!a[1]] : [])), has_class: (o, a) => o.classList.contains(a[0]),
    attr: (o, a) => a.length > 1 ? (o.setAttribute(a[0], a[1]), null) : o.getAttribute(a[0]),
    clear: o => { o.textContent = ''; return null; }, hide: o => { o.hidden = true; return null; }, show: o => { o.hidden = false; return null; },
  };
  /* fill_rect -> fillRect, если в объекте нет имени с подчёркиванием */
  const camel = (raw, name) => (name.indexOf('_') > 0 && !(name in raw)) ? name.replace(/_([a-z])/g, (m, c) => c.toUpperCase()) : name;
  function make(win) {
    const cache = new WeakMap();
    let it = null;
    const toJs = v => {
      if (typeof v === 'bigint') return Number(v);
      if (v instanceof HostObj) return v.raw;
      if (v instanceof Closure || v instanceof Native) return (...args) => { try { const r = it.callFn(v, args.map(fromJs), false, null); it.pagePump(); return toJs(r); } catch (e) { if (it.opts.onError) it.opts.onError(e); else throw e; } };
      if (Array.isArray(v)) return v.map(toJs);
      if (v instanceof Dec) return Number(decStr(v));
      if (v !== null && typeof v === 'object' && !(v instanceof Stream)) { const o = {}; for (const k of Object.keys(v)) o[k] = toJs(v[k]); return o; }
      return v;
    };
    const fromJs = (v, self) => {
      if (v === undefined || v === null) return null;
      if (typeof v === 'number') return Number.isInteger(v) ? BigInt(v) : v;
      if (typeof v === 'string' || typeof v === 'boolean') return v;
      if (typeof v === 'bigint') return v;
      if (typeof v === 'function') return nat(v.name || 'js', a => fromJs(v.apply(self, a.map(toJs))));
      if (ArrayBuffer.isView(v) && !(v instanceof DataView)) return Array.from(v, x => (Number.isInteger(x) ? BigInt(x) : x));   /* getImageData().data и т.п. — копия массивом */
      if (Array.isArray(v) || (typeof NodeList !== 'undefined' && (v instanceof NodeList || v instanceof HTMLCollection))) return Array.from(v).map(x => fromJs(x));
      return wrap(v);
    };
    const evt = (el, name) => new Listenable(cb => el.addEventListener(name, e => {
      if (name === 'submit') e.preventDefault();
      const tp = (e.changedTouches && e.changedTouches[0]) || (e.touches && e.touches[0]) || e;   /* касание: x/y из первого пальца */
      const o = { type: e.type, target: fromJs(e.target), key: e.key === undefined ? null : e.key, x: tp.clientX === undefined ? null : BigInt(Math.round(tp.clientX)), y: tp.clientY === undefined ? null : BigInt(Math.round(tp.clientY)),
        value: e.target && e.target.value !== undefined ? e.target.value : null, prevent: nat('prevent', () => { e.preventDefault(); return null; }), raw: wrap(e) };
      cb(o);
    }));
    function wrap(raw) {
      if (cache.has(raw)) return cache.get(raw);
      const isEl = typeof Element !== 'undefined' && raw instanceof Element;
      const kind = isEl ? 'element' : (raw === win ? 'window' : 'js');
      const h = new HostObj(kind, (name, self, n) => {
        if (isEl) {
          if (name.startsWith('on_')) return evt(raw, name.slice(3));
          if (name === 'on') return nat('on', a => evt(raw, String(a[0])));
          if (SUGAR_METH[name]) return nat(name, a => fromJs(SUGAR_METH[name](raw, a.map(toJs)), raw));
          if (name === 'style') return wrapStyle(raw.style);
          if (name === 'data') return wrapStyle(raw.dataset);
          if (SUGAR_GET[name]) return fromJs(raw[SUGAR_GET[name]]);
        }
        if (name === 'on' || name.startsWith('on_')) { if (raw && raw.addEventListener) return name === 'on' ? nat('on', a => evt(raw, String(a[0]))) : evt(raw, name.slice(3)); }
        const v = raw[camel(raw, name)];
        if (v === undefined) return null;
        return fromJs(v, raw);
      }, (name, val, self, n) => {
        const k = isEl && SUGAR_GET[name] ? SUGAR_GET[name] : camel(raw, name);
        if (name === 'class' && isEl) raw.className = String(val); else raw[k] = toJs(val);
      }, raw);
      cache.set(raw, h); return h;
    }
    function wrapStyle(st) {
      return new HostObj('style', (name) => { const v = st[name.replace(/_/g, '-')] !== undefined ? st[name.replace(/_/g, '-')] : st[name]; return v === undefined ? null : fromJs(v); },
        (name, val) => { const k = name.replace(/_([a-z])/g, (m, c) => c.toUpperCase()); st[k] = String(toJs(val)); }, st);
    }
    return { toJs: v => toJs(v), fromJs: v => fromJs(v), attach(interp, doc) {
      it = interp; const g = interp.globals.vars; const def = (k, v) => g.set(k, { v, mut: false });
      const q = (root, sel) => { const e = root.querySelector(sel); return e ? wrap(e) : null; };
      def('query', nat('query', a => q(doc, String(a[0]))));
      def('query_all', nat('query_all', a => Array.from(doc.querySelectorAll(String(a[0]))).map(wrap)));
      def('create', nat('create', a => { const e = doc.createElement(String(a[0])); if (a.length > 1) e.textContent = String(a[1]); return wrap(e); }));
      def('page', new HostObj('page', (name) => {
        if (name === 'title') return doc.title; if (name === 'body') return wrap(doc.body); if (name === 'url') return win.location.href;
        if (name === 'alert') return nat('alert', a => { win.alert(String(a[0])); return null; });
        if (name === 'reload') return nat('reload', () => { win.location.reload(); return null; });
        return undefined;
      }, (name, val) => { if (name === 'title') doc.title = String(val); else throw new PrismError('page.' + name + ' is read-only'); }, doc));
      def('alert', nat('alert', a => { win.alert(a.length ? String(a[0]) : ''); return null; }));
      def('confirm', nat('confirm', a => !!win.confirm(a.length ? String(a[0]) : '')));
      def('prompt', nat('prompt', a => { const r = win.prompt(a.length ? String(a[0]) : '', a.length > 1 ? String(a[1]) : ''); return r === null ? null : r; }));   /* none, если нажали «Отмена» */
      def('every', nat('every', a => new Listenable(cb => { win.setInterval(() => cb(null), Number(a[0])); })));
      def('after', nat('after', a => new Listenable(cb => { win.setTimeout(() => cb(null), Number(a[0])); })));
      def('storage', new HostObj('storage', (name) => {
        const ls = win.localStorage;
        if (name === 'get') return nat('get', a => { const v = ls.getItem(String(a[0])); return v === null ? null : v; });
        if (name === 'set') return nat('set', a => { ls.setItem(String(a[0]), String(a[1])); return null; });
        if (name === 'remove') return nat('remove', a => { ls.removeItem(String(a[0])); return null; });
        return undefined;
      }, () => { throw new PrismError('use storage.set(key, value)'); }, null));
      def('js', wrap(win));   /* window: js.Telegram.WebApp.ready(), js.console.log(x) … */
    } };
  }
  /* window.prism / window.prismflow существуют сразу при загрузке prism.js (обычный <script> на странице идёт раньше старта Prism):
     до старта у них есть только onready(cb), после старта они ведут в Prism-область страницы */
  let live = null; const pending = [], pre = { onready: cb => { pending.push(cb); } };
  const stub = new Proxy({}, {
    get: (_, n) => Reflect.get(live || pre, n), set: (_, n, v) => Reflect.set(live || pre, n, v), has: (_, n) => Reflect.has(live || pre, n),
    ownKeys: () => Reflect.ownKeys(live || pre), getOwnPropertyDescriptor: (_, n) => Reflect.getOwnPropertyDescriptor(live || pre, n),
  });
  function install(win) { if (!win.prism) win.prism = stub; win.prismflow = stub; }
  function start(opts) {
    opts = opts || {};
    const win = opts.window || window, doc = win.document;
    const scripts = Array.from(doc.querySelectorAll('script[type="text/prism"]'));
    const bridge = make(win);
    const out = doc.getElementById('prism-out');
    const report = (e, src) => {
      const msg = fmtError(e, src || '');
      win.console.error(msg);
      if (opts.showErrors !== false) { let box = doc.getElementById('prism-errors'); if (!box) { box = doc.createElement('pre'); box.id = 'prism-errors'; box.style.cssText = 'position:fixed;left:0;right:0;bottom:0;margin:0;padding:8px;background:#400;color:#fcc;font:12px monospace;white-space:pre-wrap;max-height:40%;overflow:auto;z-index:99999'; doc.body.appendChild(box); } box.textContent += msg + '\n'; }
    };
    const it = new Interp({ print: s => { win.console.log(s); if (out) out.textContent += s + '\n'; }, stdin: [], page: true, onError: e => report(e), files: opts.files || {} });
    bridge.attach(it, doc);
    /* prism.f(2), prism.x = 5 — обращение из обычного JS к тому, что объявлено в Prism-скриптах страницы */
    it.pageEnv = it.pageEnv || new Env(it.globals);
    const penv = it.pageEnv, readyCbs = pending; let isReady = false;
    const callJs = (v, args) => { const r = it.callFn(v, args.map(a => bridge.fromJs(a)), false, null); it.pagePump(); return bridge.toJs(r); };
    const api = new Proxy({}, {
      get(_, name) {
        if (typeof name !== 'string') return undefined;
        const b = penv.lookup(name);
        if (b) { const v = b.v; return (v instanceof Closure || v instanceof Native) ? (...args) => callJs(v, args) : bridge.toJs(v); }
        if (name === 'run') return src => { const t0 = it.t0; try { it.runMain(String(src)); } finally { it.t0 = t0; } };
        if (name === 'onready') return cb => { if (isReady) cb(); else readyCbs.push(cb); };
        return undefined;
      },
      set(_, name, val) {
        if (typeof name !== 'string') return false;
        const b = penv.lookup(name);
        if (b && !b.mut) throw new TypeError('prism.' + name + ' is declared with "=" (constant); declare it with ":=" to change it from JS');
        if (b) b.v = bridge.fromJs(val); else penv.vars.set(name, { v: bridge.fromJs(val), mut: true });
        return true;
      },
      has(_, name) { return typeof name === 'string' && !!penv.lookup(name); },
      ownKeys() { return Array.from(penv.vars.keys ? penv.vars.keys() : []); },
      getOwnPropertyDescriptor(_, name) { return penv.vars.get(name) ? { configurable: true, enumerable: true, writable: true } : undefined; },
    });
    live = api; install(win);
    let chain = Promise.resolve();
    const srcs = scripts.map(s => s.src ? fetch(s.src).then(r => { if (!r.ok) throw new Error(s.src + ': ' + r.status); return r.text(); }) : Promise.resolve(s.textContent));
    return Promise.all(srcs).then(all => { for (const src of all) { try { it.runMain(src); } catch (e) { report(e, src); } } isReady = true; readyCbs.splice(0).forEach(cb => { try { cb(); } catch (e) { win.console.error(e); } }); try { win.dispatchEvent(new win.Event('prismready')); } catch (e) {} return it; }, e => { win.console.error(String(e)); });
  }
  return { start, install };
})();
if (typeof document !== 'undefined' && typeof module === 'undefined') {
  PrismWeb.install(window);
  const go = () => { if (!document.querySelector('script[type="text/prism"]')) return; PrismWeb.start(); };
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', go); else go();
}
