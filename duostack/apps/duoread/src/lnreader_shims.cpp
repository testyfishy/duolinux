#include "lnreader_shims.h"

namespace duoread {

namespace {

// Self-contained LNReader v3 compatibility layer executed inside QuickJS-NG.
// Bridges network & storage to native C++ functions (__duoHttpFetch, __duoStorage*).
const char kLnReaderShimsJs[] = R"DUOJS(
(function(global) {
  'use strict';

  // --- Base64 & UTF-8 helpers ---
  const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=';
  if (typeof global.btoa !== 'function') {
    global.btoa = function(input) {
      const str = String(input);
      let out = '';
      for (let i = 0; i < str.length; i += 3) {
        const a = str.charCodeAt(i) & 0xff;
        const b = i + 1 < str.length ? (str.charCodeAt(i + 1) & 0xff) : NaN;
        const c = i + 2 < str.length ? (str.charCodeAt(i + 2) & 0xff) : NaN;
        const e1 = a >> 2;
        const e2 = ((a & 3) << 4) | (isNaN(b) ? 0 : (b >> 4));
        const e3 = isNaN(b) ? 64 : (((b & 15) << 2) | (isNaN(c) ? 0 : (c >> 6)));
        const e4 = isNaN(c) ? 64 : (c & 63);
        out += B64[e1] + B64[e2] + B64[e3] + B64[e4];
      }
      return out;
    };
  }
  if (typeof global.atob !== 'function') {
    global.atob = function(input) {
      const str = String(input).replace(/=+$/, '').replace(/\s+/g, '');
      let out = '';
      for (let i = 0; i < str.length; ) {
        const e1 = B64.indexOf(str[i++]);
        const e2 = B64.indexOf(str[i++]);
        const e3 = i < str.length ? B64.indexOf(str[i++]) : 64;
        const e4 = i < str.length ? B64.indexOf(str[i++]) : 64;
        const a = (e1 << 2) | (e2 >> 4);
        const b = ((e2 & 15) << 4) | (e3 >> 2);
        const c = ((e3 & 3) << 6) | e4;
        out += String.fromCharCode(a);
        if (e3 !== 64 && e3 !== -1) out += String.fromCharCode(b);
        if (e4 !== 64 && e4 !== -1) out += String.fromCharCode(c);
      }
      return out;
    };
  }

  function utf8ToBytes(str) {
    const s = String(str);
    const bytes = [];
    for (let i = 0; i < s.length; i++) {
      let c = s.charCodeAt(i);
      if (c < 0x80) bytes.push(c);
      else if (c < 0x800) bytes.push(0xc0 | (c >> 6), 0x80 | (c & 0x3f));
      else if (c >= 0xd800 && c <= 0xdbff && i + 1 < s.length) {
        const c2 = s.charCodeAt(++i);
        const cp = 0x10000 + (((c & 0x3ff) << 10) | (c2 & 0x3ff));
        bytes.push(0xf0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3f), 0x80 | ((cp >> 6) & 0x3f), 0x80 | (cp & 0x3f));
      } else {
        bytes.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 0x3f), 0x80 | (c & 0x3f));
      }
    }
    return new Uint8Array(bytes);
  }
  function bytesToUtf8(arr) {
    const bytes = arr instanceof Uint8Array ? arr : new Uint8Array(arr || []);
    let out = '';
    for (let i = 0; i < bytes.length; ) {
      const b0 = bytes[i++];
      if (b0 < 0x80) out += String.fromCharCode(b0);
      else if ((b0 & 0xe0) === 0xc0) out += String.fromCharCode(((b0 & 0x1f) << 6) | (bytes[i++] & 0x3f));
      else if ((b0 & 0xf0) === 0xe0) out += String.fromCharCode(((b0 & 0x0f) << 12) | ((bytes[i++] & 0x3f) << 6) | (bytes[i++] & 0x3f));
      else {
        const cp = ((b0 & 0x07) << 18) | ((bytes[i++] & 0x3f) << 12) | ((bytes[i++] & 0x3f) << 6) | (bytes[i++] & 0x3f);
        const off = cp - 0x10000;
        out += String.fromCharCode(0xd800 + (off >> 10), 0xdc00 + (off & 0x3ff));
      }
    }
    return out;
  }
  if (typeof global.TextEncoder === 'undefined') {
    global.TextEncoder = function() {};
    global.TextEncoder.prototype.encode = utf8ToBytes;
  }
  if (typeof global.TextDecoder === 'undefined') {
    global.TextDecoder = function() {};
    global.TextDecoder.prototype.decode = bytesToUtf8;
  }
  if (typeof global.console === 'undefined') {
    global.console = { log: function(){}, warn: function(){}, error: function(){}, debug: function(){} };
  }
  if (typeof global.setTimeout !== 'function') {
    global.setTimeout = function(fn) { try { fn(); } catch (_) {} return 1; };
    global.clearTimeout = function() {};
  }

  // --- URLSearchParams / URL / Headers / FormData ---
  class URLSearchParamsPoly {
    constructor(init) {
      this._entries = [];
      if (typeof init === 'string') {
        const s = init.startsWith('?') ? init.slice(1) : init;
        if (s) {
          for (const part of s.split('&')) {
            if (!part) continue;
            const eq = part.indexOf('=');
            const k = decodeURIComponent((eq >= 0 ? part.slice(0, eq) : part).replace(/\+/g, ' '));
            const v = eq >= 0 ? decodeURIComponent(part.slice(eq + 1).replace(/\+/g, ' ')) : '';
            this._entries.push([k, v]);
          }
        }
      } else if (init && typeof init === 'object') {
        if (Array.isArray(init)) {
          for (const pair of init) this._entries.push([String(pair[0]), String(pair[1])]);
        } else {
          for (const k of Object.keys(init)) this._entries.push([String(k), String(init[k])]);
        }
      }
    }
    append(k, v) { this._entries.push([String(k), String(v)]); }
    set(k, v) {
      const ks = String(k);
      this._entries = this._entries.filter(p => p[0] !== ks);
      this._entries.push([ks, String(v)]);
    }
    get(k) { const p = this._entries.find(e => e[0] === String(k)); return p ? p[1] : null; }
    getAll(k) { return this._entries.filter(e => e[0] === String(k)).map(e => e[1]); }
    has(k) { return this._entries.some(e => e[0] === String(k)); }
    delete(k) { this._entries = this._entries.filter(e => e[0] !== String(k)); }
    forEach(cb) { for (const [k, v] of this._entries) cb(v, k, this); }
    entries() { return this._entries[Symbol.iterator](); }
    [Symbol.iterator]() { return this._entries[Symbol.iterator](); }
    toString() {
      return this._entries.map(([k, v]) => encodeURIComponent(k) + '=' + encodeURIComponent(v)).join('&');
    }
  }
  if (typeof global.URLSearchParams === 'undefined') global.URLSearchParams = URLSearchParamsPoly;

  class URLPoly {
    constructor(url, base) {
      let full = String(url);
      if (base && !/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(full)) {
        const b = new URLPoly(base);
        if (full.startsWith('//')) full = b.protocol + full;
        else if (full.startsWith('/')) full = b.origin + full;
        else {
          const dir = b.pathname.replace(/[^/]*$/, '');
          full = b.origin + dir + full;
        }
      }
      const m = full.match(/^([a-zA-Z][a-zA-Z0-9+.-]*:)\/\/([^/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$/);
      if (!m) throw new TypeError('Invalid URL: ' + full);
      this.protocol = m[1].toLowerCase();
      this.host = m[2];
      const hp = this.host.split(':');
      this.hostname = hp[0];
      this.port = hp[1] || '';
      this.origin = this.protocol + '//' + this.host;
      this.pathname = m[3] || '/';
      this._search = m[4] || '';
      this.hash = m[5] || '';
      this.searchParams = new global.URLSearchParams(this._search);
    }
    get search() {
      const s = this.searchParams.toString();
      return s ? ('?' + s) : '';
    }
    set search(v) {
      this._search = String(v || '');
      this.searchParams = new global.URLSearchParams(this._search);
    }
    get href() {
      return this.origin + this.pathname + this.search + this.hash;
    }
    toString() { return this.href; }
  }
  if (typeof global.URL === 'undefined') global.URL = URLPoly;

  class HeadersPoly {
    constructor(init) {
      this._map = Object.create(null);
      if (init instanceof HeadersPoly) {
        for (const k of Object.keys(init._map)) this._map[k] = init._map[k];
      } else if (init && typeof init === 'object') {
        for (const k of Object.keys(init)) this._map[k.toLowerCase()] = String(init[k]);
      }
    }
    get(k) { const v = this._map[String(k).toLowerCase()]; return v === undefined ? null : v; }
    set(k, v) { this._map[String(k).toLowerCase()] = String(v); }
    append(k, v) {
      const lk = String(k).toLowerCase();
      this._map[lk] = this._map[lk] ? (this._map[lk] + ', ' + String(v)) : String(v);
    }
    has(k) { return Object.prototype.hasOwnProperty.call(this._map, String(k).toLowerCase()); }
    delete(k) { delete this._map[String(k).toLowerCase()]; }
    forEach(cb) { for (const k of Object.keys(this._map)) cb(this._map[k], k, this); }
    toPlainObject() { return Object.assign({}, this._map); }
  }
  if (typeof global.Headers === 'undefined') global.Headers = HeadersPoly;

  class FormDataPoly {
    constructor() { this._parts = []; }
    append(name, value) { this._parts.push([String(name), String(value)]); }
    set(name, value) {
      const k = String(name);
      this._parts = this._parts.filter(p => p[0] !== k);
      this._parts.push([k, String(value)]);
    }
    get(name) { const p = this._parts.find(x => x[0] === String(name)); return p ? p[1] : null; }
    entries() { return this._parts[Symbol.iterator](); }
    toUrlEncoded() {
      return this._parts.map(([k, v]) => encodeURIComponent(k) + '=' + encodeURIComponent(v)).join('&');
    }
  }
  if (typeof global.FormData === 'undefined') global.FormData = FormDataPoly;

  // --- HTML Entity Decoder & Encoder ---
  const NAMED_ENTITIES = {
    amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00a0',
    mdash: '\u2014', ndash: '\u2013', hellip: '\u2026', lsquo: '\u2018',
    rsquo: '\u2019', ldquo: '\u201c', rdquo: '\u201d', copy: '\u00a9',
    reg: '\u00ae', trade: '\u2122', bull: '\u2022', middot: '\u00b7',
    laquo: '\u00ab', raquo: '\u00bb', times: '\u00d7', divide: '\u00f7'
  };
  function decodeEntities(str) {
    if (!str || str.indexOf('&') < 0) return str || '';
    return str.replace(/&(#x[0-9a-fA-F]+|#\d+|[a-zA-Z]+);/g, function(m, code) {
      if (code[0] === '#') {
        const n = code[1] === 'x' || code[1] === 'X' ? parseInt(code.slice(2), 16) : parseInt(code.slice(1), 10);
        if (!isNaN(n) && n >= 0 && n <= 0x10ffff) {
          try { return String.fromCodePoint(n); } catch (_) { return m; }
        }
        return m;
      }
      const mapped = NAMED_ENTITIES[code.toLowerCase()];
      return mapped !== undefined ? mapped : m;
    });
  }
  function escapeHtmlText(str) {
    return String(str).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }
  function escapeHtmlAttr(str) {
    return escapeHtmlText(str).replace(/"/g, '&quot;');
  }

  // --- Lightweight HTML5 Tokenizer & DOM Tree (powers htmlparser2 + cheerio) ---
  const VOID_TAGS = new Set([
    'area','base','br','col','embed','hr','img','input','link','meta','param','source','track','wbr'
  ]);
  const RAW_TEXT_TAGS = new Set(['script', 'style', 'textarea', 'title']);

  function parseAttributes(raw) {
    const attribs = Object.create(null);
    if (!raw) return attribs;
    const re = /([^\s=/>"']+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'=<>`]+)))?/g;
    let m;
    while ((m = re.exec(raw)) !== null) {
      const k = m[1].toLowerCase();
      const v = m[2] !== undefined ? m[2] : (m[3] !== undefined ? m[3] : (m[4] !== undefined ? m[4] : ''));
      attribs[k] = decodeEntities(v);
    }
    return attribs;
  }

  class HtmlParser2 {
    constructor(handler) {
      this._h = handler || {};
      this._buf = '';
      this._paused = false;
    }
    isVoidElement(tagName) {
      return VOID_TAGS.has(String(tagName || '').toLowerCase());
    }
    reset() {
      this._buf = '';
      this._paused = false;
    }
    pause() { this._paused = true; }
    resume() { this._paused = false; }
    parseComplete(chunk) { this.reset(); this.end(chunk); }
    write(chunk) {
      if (chunk) this._buf += String(chunk);
    }
    end(chunk) {
      if (chunk) this._buf += String(chunk);
      const s = this._buf;
      this._buf = '';
      const h = this._h;
      let i = 0;
      const len = s.length;
      while (i < len) {
        const lt = s.indexOf('<', i);
        if (lt < 0) {
          if (i < len && h.ontext) h.ontext(decodeEntities(s.slice(i)));
          break;
        }
        if (lt > i && h.ontext) {
          h.ontext(decodeEntities(s.slice(i, lt)));
        }
        if (s.startsWith('<!--', lt)) {
          const end = s.indexOf('-->', lt + 4);
          const next = end < 0 ? len : end + 3;
          if (h.oncomment) h.oncomment(s.slice(lt + 4, end < 0 ? len : end));
          i = next;
          continue;
        }
        if (s.startsWith('<![CDATA[', lt)) {
          const end = s.indexOf(']]>', lt + 9);
          const next = end < 0 ? len : end + 3;
          if (h.ontext) h.ontext(s.slice(lt + 9, end < 0 ? len : end));
          i = next;
          continue;
        }
        if (s[lt + 1] === '!' || s[lt + 1] === '?') {
          const gt = s.indexOf('>', lt + 2);
          i = gt < 0 ? len : gt + 1;
          continue;
        }
        // Find tag end ignoring quotes
        let gt = lt + 1;
        let quote = '';
        while (gt < len) {
          const ch = s[gt];
          if (quote) {
            if (ch === quote) quote = '';
          } else {
            if (ch === '"' || ch === "'") quote = ch;
            else if (ch === '>') break;
          }
          gt++;
        }
        if (gt >= len) {
          if (h.ontext) h.ontext(decodeEntities(s.slice(lt)));
          break;
        }
        const inside = s.slice(lt + 1, gt).trim();
        i = gt + 1;
        if (!inside) continue;
        if (inside[0] === '/') {
          const closeName = inside.slice(1).trim().split(/\s+/)[0].toLowerCase();
          if (closeName && h.onclosetag) h.onclosetag(closeName);
          continue;
        }
        const selfClose = inside.endsWith('/');
        const cleanInside = selfClose ? inside.slice(0, -1).trim() : inside;
        const sp = cleanInside.search(/\s/);
        const tagName = (sp < 0 ? cleanInside : cleanInside.slice(0, sp)).toLowerCase();
        if (!tagName || !/^[a-z0-9:_-]+$/.test(tagName)) {
          if (h.ontext) h.ontext('<' + inside + '>');
          continue;
        }
        const attrRaw = sp < 0 ? '' : cleanInside.slice(sp + 1);
        const attribs = parseAttributes(attrRaw);
        if (h.onopentag) h.onopentag(tagName, attribs);
        if (selfClose || VOID_TAGS.has(tagName)) {
          if (h.onclosetag) h.onclosetag(tagName);
          continue;
        }
        if (RAW_TEXT_TAGS.has(tagName)) {
          const closeRe = new RegExp('</\\s*' + tagName + '\\s*>', 'i');
          const mClose = closeRe.exec(s.slice(i));
          if (mClose) {
            const rawText = s.slice(i, i + mClose.index);
            if (rawText && h.ontext) h.ontext(rawText);
            if (h.onclosetag) h.onclosetag(tagName);
            i = i + mClose.index + mClose[0].length;
          }
        }
      }
      if (h.onend) h.onend();
    }
  }

  function buildDomTree(html) {
    const root = { type: 'root', name: 'root', attribs: Object.create(null), children: [], parent: null };
    const stack = [root];
    const autoClosePairs = { p: new Set(['p', 'div', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'ul', 'ol', 'li', 'blockquote', 'section', 'article', 'table']),
                             li: new Set(['li']),
                             tr: new Set(['tr']),
                             td: new Set(['td', 'th']),
                             th: new Set(['td', 'th']) };
    const parser = new HtmlParser2({
      onopentag(name, attribs) {
        const cur = stack[stack.length - 1];
        if (cur && cur.type === 'tag' && autoClosePairs[cur.name] && autoClosePairs[cur.name].has(name)) {
          stack.pop();
        }
        const parent = stack[stack.length - 1];
        const node = { type: 'tag', name, attribs, children: [], parent };
        parent.children.push(node);
        if (!VOID_TAGS.has(name)) stack.push(node);
      },
      ontext(data) {
        if (!data) return;
        const parent = stack[stack.length - 1];
        parent.children.push({ type: 'text', data, parent });
      },
      onclosetag(name) {
        if (VOID_TAGS.has(name)) return;
        for (let k = stack.length - 1; k >= 1; k--) {
          if (stack[k].name === name) {
            stack.length = k;
            break;
          }
        }
      }
    });
    parser.end(html || '');
    return root;
  }

  function nodeText(node) {
    if (!node) return '';
    if (node._native) return node._text || '';
    if (node.type === 'text') return node.data || '';
    if (!node.children || !node.children.length) return '';
    let s = '';
    for (const ch of node.children) s += nodeText(ch);
    return s;
  }

  function renderNode(node) {
    if (!node) return '';
    if (node._native) return node._outerHtml || '';
    if (node.type === 'text') return escapeHtmlText(node.data || '');
    if (node.type === 'root') return node.children.map(renderNode).join('');
    let out = '<' + node.name;
    for (const k of Object.keys(node.attribs || {})) {
      out += ' ' + k + '="' + escapeHtmlAttr(node.attribs[k]) + '"';
    }
    if (VOID_TAGS.has(node.name)) return out + '>';
    out += '>';
    if (node.children) {
      for (const ch of node.children) out += renderNode(ch);
    }
    return out + '</' + node.name + '>';
  }

  function renderInnerHtml(node) {
    if (!node) return '';
    if (node._native) return node._html || '';
    if (!node.children) return '';
    return node.children.map(renderNode).join('');
  }

  function cloneNode(node, parent) {
    if (node.type === 'text') return { type: 'text', data: node.data, parent: parent || null };
    const copy = {
      type: node.type,
      name: node.name,
      attribs: Object.assign(Object.create(null), node.attribs || {}),
      children: [],
      parent: parent || null
    };
    if (node.children) {
      for (const ch of node.children) copy.children.push(cloneNode(ch, copy));
    }
    return copy;
  }

  function elementSiblings(node) {
    if (!node || !node.parent) return [];
    return node.parent.children.filter(c => c.type === 'tag');
  }

  // --- CSS Selector Engine ---
  function splitTopLevel(sel, sepChar) {
    const parts = [];
    let cur = '';
    let depthParen = 0, depthBracket = 0;
    let quote = '';
    for (let i = 0; i < sel.length; i++) {
      const ch = sel[i];
      if (quote) {
        cur += ch;
        if (ch === quote && sel[i - 1] !== '\\') quote = '';
        continue;
      }
      if (ch === '"' || ch === "'") { quote = ch; cur += ch; continue; }
      if (ch === '(') depthParen++;
      else if (ch === ')') depthParen = Math.max(0, depthParen - 1);
      else if (ch === '[') depthBracket++;
      else if (ch === ']') depthBracket = Math.max(0, depthBracket - 1);
      if (depthParen === 0 && depthBracket === 0 && ch === sepChar) {
        parts.push(cur.trim());
        cur = '';
      } else {
        cur += ch;
      }
    }
    if (cur.trim()) parts.push(cur.trim());
    return parts;
  }

  function tokenizeSelector(sel) {
    // Returns sequence of { comb: ' ' | '>' | '+' | '~', simple: '...' }
    const tokens = [];
    let i = 0;
    const s = sel.trim();
    const n = s.length;
    let comb = ' ';
    while (i < n) {
      while (i < n && /\s/.test(s[i])) i++;
      if (i >= n) break;
      if (s[i] === '>' || s[i] === '+' || s[i] === '~') {
        comb = s[i++];
        while (i < n && /\s/.test(s[i])) i++;
      }
      let start = i;
      let dp = 0, db = 0, q = '';
      while (i < n) {
        const ch = s[i];
        if (q) { if (ch === q && s[i - 1] !== '\\') q = ''; i++; continue; }
        if (ch === '"' || ch === "'") { q = ch; i++; continue; }
        if (ch === '(') dp++;
        else if (ch === ')') dp = Math.max(0, dp - 1);
        else if (ch === '[') db++;
        else if (ch === ']') db = Math.max(0, db - 1);
        if (dp === 0 && db === 0 && (/\s/.test(ch) || ch === '>' || ch === '+' || ch === '~')) break;
        i++;
      }
      const simple = s.slice(start, i).trim();
      if (simple) {
        tokens.push({ comb: tokens.length === 0 ? '' : comb, simple });
        comb = ' ';
      }
    }
    return tokens;
  }

  function matchSimple(node, simple) {
    if (!node || node.type !== 'tag') return false;
    if (!simple || simple === '*') return true;
    let i = 0;
    const n = simple.length;
    while (i < n) {
      const ch = simple[i];
      if (ch === '#') {
        const start = ++i;
        while (i < n && !/[.#:\[\s]/.test(simple[i])) i++;
        const id = simple.slice(start, i);
        if ((node.attribs.id || '') !== id) return false;
      } else if (ch === '.') {
        const start = ++i;
        while (i < n && !/[.#:\[\s]/.test(simple[i])) i++;
        const cls = simple.slice(start, i);
        const clsList = (node.attribs['class'] || '').split(/\s+/);
        if (!clsList.includes(cls)) return false;
      } else if (ch === '[') {
        const start = ++i;
        let q = '';
        while (i < n) {
          if (q) { if (simple[i] === q) q = ''; }
          else if (simple[i] === '"' || simple[i] === "'") q = simple[i];
          else if (simple[i] === ']') break;
          i++;
        }
        const expr = simple.slice(start, i).trim();
        if (i < n && simple[i] === ']') i++;
        const m = expr.match(/^([^\s=~*^$|!]+)\s*(?:([~*^$|!]?=)\s*(?:"([^"]*)"|'([^']*)'|([^\s\]]+)))?$/);
        if (!m) return false;
        const attrName = m[1].toLowerCase();
        const op = m[2];
        const val = m[3] !== undefined ? m[3] : (m[4] !== undefined ? m[4] : (m[5] || ''));
        const has = Object.prototype.hasOwnProperty.call(node.attribs, attrName);
        if (!op) { if (!has) return false; }
        else {
          const actual = has ? String(node.attribs[attrName]) : '';
          if (op === '!=') { if (has && actual === val) return false; }
          else if (!has) return false;
          else if (op === '=') { if (actual !== val) return false; }
          else if (op === '*=') { if (actual.indexOf(val) < 0) return false; }
          else if (op === '^=') { if (!actual.startsWith(val)) return false; }
          else if (op === '$=') { if (!actual.endsWith(val)) return false; }
          else if (op === '~=') { if (!actual.split(/\s+/).includes(val)) return false; }
          else if (op === '|=') { if (actual !== val && !actual.startsWith(val + '-')) return false; }
        }
      } else if (ch === ':') {
        const start = ++i;
        if (simple[i] === ':') { i++; } // ignore ::pseudo
        while (i < n && /[a-zA-Z0-9_-]/.test(simple[i])) i++;
        const pseudo = simple.slice(start, i).toLowerCase();
        let arg = '';
        if (i < n && simple[i] === '(') {
          let depth = 1;
          const aStart = ++i;
          while (i < n && depth > 0) {
            if (simple[i] === '(') depth++;
            else if (simple[i] === ')') depth--;
            if (depth > 0) i++;
          }
          arg = simple.slice(aStart, i).trim();
          if (i < n && simple[i] === ')') i++;
        }
        if (pseudo === 'not') {
          if (matchSelector(node, arg)) return false;
        } else if (pseudo === 'contains') {
          const needle = arg.replace(/^["']|["']$/g, '');
          if (nodeText(node).indexOf(needle) < 0) return false;
        } else if (pseudo === 'has') {
          if (queryDescendants([node], arg).length === 0) return false;
        } else if (pseudo === 'first-child') {
          const sibs = elementSiblings(node);
          if (sibs[0] !== node) return false;
        } else if (pseudo === 'last-child') {
          const sibs = elementSiblings(node);
          if (sibs[sibs.length - 1] !== node) return false;
        } else if (pseudo === 'nth-child') {
          const sibs = elementSiblings(node);
          const idx1 = sibs.indexOf(node) + 1;
          const a = arg.toLowerCase();
          if (a === 'odd') { if (idx1 % 2 !== 1) return false; }
          else if (a === 'even') { if (idx1 % 2 !== 0) return false; }
          else if (/^\d+$/.test(a)) { if (idx1 !== parseInt(a, 10)) return false; }
          else {
            const mn = a.match(/^(-?\d*)n(?:\s*([+-])\s*(\d+))?$/);
            if (mn) {
              const step = mn[1] === '' ? 1 : (mn[1] === '-' ? -1 : parseInt(mn[1], 10));
              const off = mn[3] ? (mn[2] === '-' ? -parseInt(mn[3], 10) : parseInt(mn[3], 10)) : 0;
              if (step === 0) { if (idx1 !== off) return false; }
              else {
                const diff = idx1 - off;
                if (diff % step !== 0 || diff / step < 0) return false;
              }
            }
          }
        } else if (pseudo === 'empty') {
          if (node.children && node.children.length > 0) return false;
        }
        // :first, :last, :eq, :gt, :lt handled at collection level in querySingle
      } else {
        const start = i;
        while (i < n && !/[.#:\[\s]/.test(simple[i])) i++;
        const tag = simple.slice(start, i).toLowerCase();
        if (tag && tag !== '*' && node.name !== tag) return false;
      }
    }
    return true;
  }

  function matchTokenChain(node, tokens, idx) {
    if (!matchSimple(node, tokens[idx].simple)) return false;
    if (idx === 0) return true;
    const comb = tokens[idx].comb;
    if (comb === '>') {
      return !!node.parent && matchTokenChain(node.parent, tokens, idx - 1);
    }
    if (comb === ' ') {
      let p = node.parent;
      while (p && p.type === 'tag') {
        if (matchTokenChain(p, tokens, idx - 1)) return true;
        p = p.parent;
      }
      return false;
    }
    if (comb === '+') {
      const sibs = elementSiblings(node);
      const pos = sibs.indexOf(node);
      return pos > 0 && matchTokenChain(sibs[pos - 1], tokens, idx - 1);
    }
    if (comb === '~') {
      const sibs = elementSiblings(node);
      const pos = sibs.indexOf(node);
      for (let k = pos - 1; k >= 0; k--) {
        if (matchTokenChain(sibs[k], tokens, idx - 1)) return true;
      }
      return false;
    }
    return false;
  }

  function matchSelector(node, selector) {
    const groups = splitTopLevel(selector, ',');
    for (const g of groups) {
      const tokens = tokenizeSelector(g);
      if (tokens.length && matchTokenChain(node, tokens, tokens.length - 1)) return true;
    }
    return false;
  }

  function collectAllTags(roots) {
    const out = [];
    const visit = (node) => {
      if (!node || !node.children) return;
      for (const ch of node.children) {
        if (ch.type === 'tag') {
          out.push(ch);
          visit(ch);
        }
      }
    };
    for (const r of roots) visit(r);
    return out;
  }

  function applyCollectionPseudo(nodes, simple) {
    const mEq = simple.match(/:eq\(\s*(-?\d+)\s*\)/i);
    if (mEq) {
      let idx = parseInt(mEq[1], 10);
      if (idx < 0) idx = nodes.length + idx;
      return (idx >= 0 && idx < nodes.length) ? [nodes[idx]] : [];
    }
    if (/:first(?![a-zA-Z0-9_-])/i.test(simple)) return nodes.length ? [nodes[0]] : [];
    if (/:last(?![a-zA-Z0-9_-])/i.test(simple)) return nodes.length ? [nodes[nodes.length - 1]] : [];
    const mGt = simple.match(/:gt\(\s*(\d+)\s*\)/i);
    if (mGt) return nodes.slice(parseInt(mGt[1], 10) + 1);
    const mLt = simple.match(/:lt\(\s*(\d+)\s*\)/i);
    if (mLt) return nodes.slice(0, parseInt(mLt[1], 10));
    return nodes;
  }

  function stripCollectionPseudos(simple) {
    return simple.replace(/:(?:first|last)(?![a-zA-Z0-9_-])|:(?:eq|gt|lt)\([^)]*\)/gi, '') || '*';
  }

  function queryDescendants(roots, selector) {
    if (!selector || !roots.length) return [];
    const groups = splitTopLevel(selector, ',');
    const seen = new Set();
    const out = [];
    const allTags = collectAllTags(roots);
    for (const g of groups) {
      const tokens = tokenizeSelector(g);
      if (!tokens.length) continue;
      const lastSimpleRaw = tokens[tokens.length - 1].simple;
      const lastClean = stripCollectionPseudos(lastSimpleRaw);
      const cleanTokens = tokens.map((t, idx) => idx === tokens.length - 1 ? { comb: t.comb, simple: lastClean } : t);
      let matched = [];
      for (const tag of allTags) {
        if (matchTokenChain(tag, cleanTokens, cleanTokens.length - 1)) matched.push(tag);
      }
      matched = applyCollectionPseudo(matched, lastSimpleRaw);
      for (const m of matched) {
        if (!seen.has(m)) { seen.add(m); out.push(m); }
      }
    }
    return out;
  }

  // --- Cheerio Implementation (Hybrid Native C++ __duoDomQuery + Full JS DOM Fallback) ---
  function wrapNativeMatch(m) {
    return {
      _native: true,
      type: 'tag',
      name: String(m.tag || '').toLowerCase(),
      attribs: m.attrs || Object.create(null),
      _text: String(m.text || ''),
      _html: String(m.html || ''),
      _outerHtml: String(m.outerHtml || ''),
      children: [],
      parent: null
    };
  }

  function cheerioLoad(html) {
    const rawHtml = String(html || '');
    let root = null;
    let mutated = false;

    const ensureRoot = () => {
      if (!root) root = buildDomTree(rawHtml);
      return root;
    };

    const canUseNativeSel = (sel) => {
      if (mutated || typeof global.__duoDomQuery !== 'function' || !sel) return false;
      if (/:(?:eq|gt|lt|has)\s*\(/i.test(sel)) return false;
      if (/:(?:first|last)(?![a-zA-Z0-9_-])/i.test(sel)) return false;
      return true;
    };

    class Cheerio {
      constructor(nodes, rootSel) {
        const list = Array.isArray(nodes) ? nodes.filter(Boolean) : (nodes ? [nodes] : []);
        this.length = list.length;
        this._sel = rootSel || null;
        for (let i = 0; i < list.length; i++) this[i] = list[i];
      }
      _nodes() {
        const a = [];
        for (let i = 0; i < this.length; i++) a.push(this[i]);
        return a;
      }
      _materialize(markMutated) {
        if (markMutated) mutated = true;
        const cur = this._nodes();
        if (!cur.some(n => n && n._native)) return cur;
        let fresh = [];
        if (this._sel) {
          fresh = queryDescendants([ensureRoot()], this._sel);
        } else {
          for (const n of cur) {
            if (n && n._native) {
              const frag = buildDomTree(n._outerHtml || '');
              for (const ch of frag.children) {
                if (ch.type === 'tag') { fresh.push(ch); break; }
              }
            } else if (n) {
              fresh.push(n);
            }
          }
        }
        for (let i = 0; i < this.length; i++) delete this[i];
        this.length = fresh.length;
        for (let i = 0; i < fresh.length; i++) this[i] = fresh[i];
        return fresh;
      }
      [Symbol.iterator]() { return this._nodes()[Symbol.iterator](); }
      toArray() { return this._nodes(); }
      get(idx) {
        if (idx === undefined) return this._nodes();
        return idx < 0 ? this[this.length + idx] : this[idx];
      }
      find(sel) {
        if (canUseNativeSel(sel) && this.length > 0 && this[0] && this[0]._native) {
          const out = [];
          for (const n of this._nodes()) {
            const sub = global.__duoDomQuery(n._html || '', sel);
            if (Array.isArray(sub)) {
              for (const m of sub) out.push(wrapNativeMatch(m));
            }
          }
          return new Cheerio(out, this._sel ? (this._sel + ' ' + sel) : null);
        }
        return new Cheerio(queryDescendants(this._materialize(false), sel));
      }
      children(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          for (const ch of (n.children || [])) {
            if (ch.type === 'tag' && (!sel || matchSelector(ch, sel))) out.push(ch);
          }
        }
        return new Cheerio(out);
      }
      contents() {
        const out = [];
        for (const n of this._materialize(false)) {
          for (const ch of (n.children || [])) out.push(ch);
        }
        return new Cheerio(out);
      }
      parent(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          if (n.parent && n.parent.type === 'tag' && (!sel || matchSelector(n.parent, sel)) && !out.includes(n.parent))
            out.push(n.parent);
        }
        return new Cheerio(out);
      }
      parents(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          let p = n.parent;
          while (p && p.type === 'tag') {
            if ((!sel || matchSelector(p, sel)) && !out.includes(p)) out.push(p);
            p = p.parent;
          }
        }
        return new Cheerio(out);
      }
      closest(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          let cur = n;
          while (cur && cur.type === 'tag') {
            if (matchSelector(cur, sel)) { if (!out.includes(cur)) out.push(cur); break; }
            cur = cur.parent;
          }
        }
        return new Cheerio(out);
      }
      next(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          const sibs = elementSiblings(n);
          const idx = sibs.indexOf(n);
          if (idx >= 0 && idx + 1 < sibs.length) {
            const nxt = sibs[idx + 1];
            if (!sel || matchSelector(nxt, sel)) out.push(nxt);
          }
        }
        return new Cheerio(out);
      }
      nextAll(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          const sibs = elementSiblings(n);
          const idx = sibs.indexOf(n);
          for (let k = idx + 1; k < sibs.length; k++) {
            if ((!sel || matchSelector(sibs[k], sel)) && !out.includes(sibs[k])) out.push(sibs[k]);
          }
        }
        return new Cheerio(out);
      }
      prev(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          const sibs = elementSiblings(n);
          const idx = sibs.indexOf(n);
          if (idx > 0) {
            const p = sibs[idx - 1];
            if (!sel || matchSelector(p, sel)) out.push(p);
          }
        }
        return new Cheerio(out);
      }
      prevAll(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          const sibs = elementSiblings(n);
          const idx = sibs.indexOf(n);
          for (let k = idx - 1; k >= 0; k--) {
            if ((!sel || matchSelector(sibs[k], sel)) && !out.includes(sibs[k])) out.push(sibs[k]);
          }
        }
        return new Cheerio(out);
      }
      siblings(sel) {
        const out = [];
        for (const n of this._materialize(false)) {
          for (const s of elementSiblings(n)) {
            if (s !== n && (!sel || matchSelector(s, sel)) && !out.includes(s)) out.push(s);
          }
        }
        return new Cheerio(out);
      }
      first() { return new Cheerio(this.length ? [this[0]] : []); }
      last() { return new Cheerio(this.length ? [this[this.length - 1]] : []); }
      eq(idx) {
        const i = idx < 0 ? this.length + idx : idx;
        return new Cheerio(i >= 0 && i < this.length ? [this[i]] : []);
      }
      slice(a, b) { return new Cheerio(this._nodes().slice(a, b)); }
      each(fn) {
        for (let i = 0; i < this.length; i++) {
          if (fn.call(this[i], i, this[i]) === false) break;
        }
        return this;
      }
      map(fn) {
        const out = [];
        for (let i = 0; i < this.length; i++) {
          const r = fn.call(this[i], i, this[i]);
          if (r !== null && r !== undefined) {
            if (Array.isArray(r)) out.push(...r);
            else out.push(r);
          }
        }
        return new Cheerio(out);
      }
      filter(pred) {
        const list = typeof pred === 'function' ? this._nodes() : this._materialize(false);
        const out = [];
        for (let i = 0; i < list.length; i++) {
          const n = list[i];
          const ok = typeof pred === 'function' ? !!pred.call(n, i, n) : matchSelector(n, pred);
          if (ok) out.push(n);
        }
        return new Cheerio(out);
      }
      not(pred) {
        const list = typeof pred === 'function' ? this._nodes() : this._materialize(false);
        const out = [];
        for (let i = 0; i < list.length; i++) {
          const n = list[i];
          const ok = typeof pred === 'function' ? !!pred.call(n, i, n) : matchSelector(n, pred);
          if (!ok) out.push(n);
        }
        return new Cheerio(out);
      }
      is(sel) {
        const list = typeof sel === 'function' ? this._nodes() : this._materialize(false);
        for (let i = 0; i < list.length; i++) {
          if (typeof sel === 'function' ? !!sel.call(list[i], i, list[i]) : matchSelector(list[i], sel)) return true;
        }
        return false;
      }
      has(sel) {
        const list = this._materialize(false);
        return new Cheerio(list.filter(el => queryDescendants([el], sel).length > 0));
      }
      text(val) {
        if (val !== undefined) {
          for (const n of this._materialize(true)) {
            n.children = [{ type: 'text', data: String(val), parent: n }];
          }
          return this;
        }
        let s = '';
        for (let i = 0; i < this.length; i++) s += nodeText(this[i]);
        return s;
      }
      html(val) {
        if (val !== undefined) {
          const frag = buildDomTree(String(val));
          for (const n of this._materialize(true)) {
            n.children = frag.children.map(c => cloneNode(c, n));
          }
          return this;
        }
        if (!this.length) return null;
        return renderInnerHtml(this[0]);
      }
      attr(name, val) {
        if (name === undefined) return this.length ? Object.assign({}, this[0].attribs || {}) : undefined;
        const lk = String(name).toLowerCase();
        if (val !== undefined) {
          for (const n of this._materialize(true)) {
            if (n.attribs) n.attribs[lk] = String(val);
          }
          return this;
        }
        if (!this.length || !this[0].attribs) return undefined;
        return this[0].attribs[lk];
      }
      removeAttr(name) {
        const lk = String(name).toLowerCase();
        for (const n of this._materialize(true)) {
          if (n.attribs) delete n.attribs[lk];
        }
        return this;
      }
      prop(name) {
        if (!this.length) return undefined;
        if (name === 'tagName' || name === 'nodeName') return (this[0].name || '').toUpperCase();
        if (name === 'outerHTML') return renderNode(this[0]);
        if (name === 'innerHTML') return renderInnerHtml(this[0]);
        return this.attr(name);
      }
      data(name) {
        if (!this.length || !this[0].attribs) return undefined;
        if (name === undefined) {
          const d = {};
          for (const k of Object.keys(this[0].attribs)) {
            if (k.startsWith('data-')) d[k.slice(5)] = this[0].attribs[k];
          }
          return d;
        }
        return this[0].attribs['data-' + String(name).toLowerCase()];
      }
      val() { return this.attr('value') || ''; }
      hasClass(cls) {
        for (const n of this._nodes()) {
          if (n.attribs && (n.attribs['class'] || '').split(/\s+/).includes(cls)) return true;
        }
        return false;
      }
      addClass(cls) {
        for (const n of this._materialize(true)) {
          if (!n.attribs) continue;
          const set = new Set((n.attribs['class'] || '').split(/\s+/).filter(Boolean));
          for (const c of String(cls).split(/\s+/).filter(Boolean)) set.add(c);
          n.attribs['class'] = Array.from(set).join(' ');
        }
        return this;
      }
      removeClass(cls) {
        for (const n of this._materialize(true)) {
          if (!n.attribs) continue;
          if (!cls) { n.attribs['class'] = ''; continue; }
          const rm = new Set(String(cls).split(/\s+/).filter(Boolean));
          n.attribs['class'] = (n.attribs['class'] || '').split(/\s+/).filter(c => c && !rm.has(c)).join(' ');
        }
        return this;
      }
      remove() {
        for (const n of this._materialize(true)) {
          if (n.parent && n.parent.children) {
            const idx = n.parent.children.indexOf(n);
            if (idx >= 0) n.parent.children.splice(idx, 1);
            n.parent = null;
          }
        }
        return this;
      }
      empty() {
        for (const n of this._materialize(true)) n.children = [];
        return this;
      }
      append(content) {
        const frag = typeof content === 'string' ? buildDomTree(content).children : (content instanceof Cheerio ? content._materialize(false) : [content]);
        for (const n of this._materialize(true)) {
          if (!n.children) n.children = [];
          for (const c of frag) n.children.push(cloneNode(c, n));
        }
        return this;
      }
      prepend(content) {
        const frag = typeof content === 'string' ? buildDomTree(content).children : (content instanceof Cheerio ? content._materialize(false) : [content]);
        for (const n of this._materialize(true)) {
          if (!n.children) n.children = [];
          const clones = frag.map(c => cloneNode(c, n));
          n.children.unshift(...clones);
        }
        return this;
      }
      replaceWith(content) {
        const frag = typeof content === 'string' ? buildDomTree(content).children : (content instanceof Cheerio ? content._materialize(false) : [content]);
        for (const n of this._materialize(true)) {
          if (!n.parent || !n.parent.children) continue;
          const idx = n.parent.children.indexOf(n);
          if (idx >= 0) {
            const clones = frag.map(c => cloneNode(c, n.parent));
            n.parent.children.splice(idx, 1, ...clones);
          }
        }
        return this;
      }
      clone() { return new Cheerio(this._materialize(false).map(n => cloneNode(n, null))); }
    }

    function $(selector, context) {
      if (!selector) return new Cheerio([]);
      if (selector instanceof Cheerio) return selector;
      if (typeof selector === 'object') {
        if (Array.isArray(selector)) return new Cheerio(selector);
        return new Cheerio([selector]);
      }
      const s = String(selector).trim();
      if (s.startsWith('<')) return new Cheerio(buildDomTree(s).children);
      if (!context && canUseNativeSel(s)) {
        const hits = global.__duoDomQuery(rawHtml, s);
        if (Array.isArray(hits))
          return new Cheerio(hits.map(wrapNativeMatch), s);
      }
      const r = ensureRoot();
      let roots = [r];
      if (context) {
        if (context instanceof Cheerio) roots = context._materialize(false);
        else if (typeof context === 'string') roots = queryDescendants([r], context);
        else if (typeof context === 'object') roots = [context];
      }
      return new Cheerio(queryDescendants(roots, s), context ? null : s);
    }
    $.root = function() { return new Cheerio([ensureRoot()]); };
    $.html = function(el) {
      if (el === undefined) return mutated ? renderInnerHtml(ensureRoot()) : rawHtml;
      if (el instanceof Cheerio) return el._nodes().map(renderNode).join('');
      if (typeof el === 'string') return $(el)._nodes().map(renderNode).join('');
      return renderNode(el);
    };
    $.text = function(el) {
      if (el === undefined) return nodeText(ensureRoot());
      if (el instanceof Cheerio) return el.text();
      return nodeText(el);
    };
    return $;
  }

  // Pure-JS DOM benchmark entry point for A/B comparison against Native C++ __duoDomQuery
  global.__duoDomBenchJsOnly = function(html, selector) {
    const r = buildDomTree(String(html || ''));
    return queryDescendants([r], String(selector || '')).map(n => ({
      tag: n.name,
      text: nodeText(n),
      html: renderInnerHtml(n),
      attrs: n.attribs
    }));
  };

  // --- Lightweight dayjs shim ---
  function createDayjs(input) {
    let d;
    if (input instanceof Date) d = new Date(input.getTime());
    else if (input && typeof input.toDate === 'function') d = input.toDate();
    else if (typeof input === 'number') d = new Date(input);
    else if (typeof input === 'string' && input.trim()) {
      const parsed = Date.parse(input);
      d = isNaN(parsed) ? new Date() : new Date(parsed);
    } else d = new Date();
    const pad = (n) => (n < 10 ? '0' + n : '' + n);
    const api = {
      $d: d,
      toDate: () => new Date(d.getTime()),
      valueOf: () => d.getTime(),
      unix: () => Math.floor(d.getTime() / 1000),
      toISOString: () => d.toISOString(),
      isValid: () => !isNaN(d.getTime()),
      year: () => d.getFullYear(),
      month: () => d.getMonth(),
      date: () => d.getDate(),
      hour: () => d.getHours(),
      minute: () => d.getMinutes(),
      second: () => d.getSeconds(),
      subtract(val, unit) { return api.add(-Number(val || 0), unit); },
      add(val, unit) {
        const n = Number(val || 0);
        const u = String(unit || 'ms').toLowerCase().replace(/s$/, '');
        const next = new Date(d.getTime());
        if (u === 'year' || u === 'y') next.setFullYear(next.getFullYear() + n);
        else if (u === 'month' || u === 'm') next.setMonth(next.getMonth() + n);
        else if (u === 'week' || u === 'w') next.setDate(next.getDate() + n * 7);
        else if (u === 'day' || u === 'd') next.setDate(next.getDate() + n);
        else if (u === 'hour' || u === 'h') next.setHours(next.getHours() + n);
        else if (u === 'minute' || u === 'min') next.setMinutes(next.getMinutes() + n);
        else if (u === 'second') next.setSeconds(next.getSeconds() + n);
        else next.setTime(next.getTime() + n);
        return createDayjs(next);
      },
      format(fmt) {
        if (!fmt) return d.toISOString();
        return String(fmt)
          .replace(/YYYY/g, String(d.getFullYear()))
          .replace(/MM/g, pad(d.getMonth() + 1))
          .replace(/DD/g, pad(d.getDate()))
          .replace(/HH/g, pad(d.getHours()))
          .replace(/mm/g, pad(d.getMinutes()))
          .replace(/ss/g, pad(d.getSeconds()));
      }
    };
    return api;
  }
  createDayjs.extend = function() {};
  createDayjs.unix = function(s) { return createDayjs(Number(s) * 1000); };

  // --- LNReader @libs/fetch bridged to C++ __duoHttpFetch ---
  async function fetchApi(url, init) {
    const opts = init || {};
    const method = String(opts.method || 'GET').toUpperCase();
    const hdrObj = {};
    if (opts.headers instanceof HeadersPoly) {
      Object.assign(hdrObj, opts.headers.toPlainObject());
    } else if (opts.headers && typeof opts.headers === 'object') {
      for (const k of Object.keys(opts.headers)) hdrObj[k] = String(opts.headers[k]);
    }
    let bodyStr = '';
    if (opts.body !== undefined && opts.body !== null) {
      if (opts.body instanceof FormDataPoly) {
        bodyStr = opts.body.toUrlEncoded();
        if (!hdrObj['Content-Type'] && !hdrObj['content-type'])
          hdrObj['Content-Type'] = 'application/x-www-form-urlencoded';
      } else if (opts.body instanceof URLSearchParamsPoly) {
        bodyStr = opts.body.toString();
        if (!hdrObj['Content-Type'] && !hdrObj['content-type'])
          hdrObj['Content-Type'] = 'application/x-www-form-urlencoded';
      } else if (typeof opts.body === 'string') {
        bodyStr = opts.body;
      } else {
        bodyStr = JSON.stringify(opts.body);
      }
    }
    const rawRes = __duoHttpFetch(String(url), method, JSON.stringify(hdrObj), bodyStr);
    const res = JSON.parse(rawRes);
    const respHeaders = new HeadersPoly(res.headers || {});
    return {
      ok: !!res.ok,
      status: res.status || 0,
      statusText: res.statusText || '',
      url: res.url || String(url),
      headers: respHeaders,
      text: async () => String(res.body || ''),
      json: async () => JSON.parse(res.body || 'null'),
      arrayBuffer: async () => utf8ToBytes(res.body || '').buffer,
    };
  }
  async function fetchText(url, init) {
    const r = await fetchApi(url, init);
    return r.text();
  }
  async function fetchProto(protoInit, url, init) {
    return fetchApi(url, init);
  }
  global.fetch = fetchApi;

  // --- LNReader Constants & Helpers ---
  const NovelStatus = {
    Unknown: 'Unknown',
    Ongoing: 'Ongoing',
    Completed: 'Completed',
    Licensed: 'Licensed',
    PublishingFinished: 'Publishing Finished',
    Cancelled: 'Cancelled',
    OnHiatus: 'On Hiatus',
    STUB: 'STUB',
    Inactive: 'Inactive',
  };
  const FilterTypes = {
    TextInput: 'Text',
    Picker: 'Picker',
    CheckboxGroup: 'Checkbox',
    Switch: 'Switch',
    ExcludableCheckboxGroup: 'XCheckbox',
    MultiText: 'MultiText',
  };
  const PluginError = {
    Captcha: 'Captcha error, please open in webview',
    Cloudflare: 'Cloudflare is blocking requests. Try again later.',
    RateLimited: 'Too many requests (429). Please try again later.',
    NotFound: 'Content not found (404).',
    NovelNotFound: 'Novel not found (404).',
    ChapterNotFound: 'Chapter not found (404).',
    AuthRequired: 'Authentication required.',
    EmptyContent: 'No readable content was found.',
    InvalidResponse: 'Invalid response from source.',
    NetworkError: 'Could not reach site.',
  };
  function createPluginError(code, msg) {
    const err = new Error(msg || code || 'Plugin error');
    err.code = code;
    err.isPluginError = true;
    return err;
  }
  function isPluginError(e) { return !!(e && e.isPluginError); }
  function isChallengeHtml(html) {
    const s = String(html || '');
    return s.indexOf('cf-browser-verification') >= 0 || s.indexOf('Just a moment...') >= 0;
  }
  function assertNoChallenge(html) {
    if (isChallengeHtml(html)) throw createPluginError(PluginError.Cloudflare);
  }
  function httpError(status) {
    if (status === 404) return createPluginError(PluginError.NotFound);
    if (status === 429) return createPluginError(PluginError.RateLimited);
    if (status === 401 || status === 403) return createPluginError(PluginError.AuthRequired);
    return createPluginError(PluginError.NetworkError, 'HTTP ' + status);
  }
  function checkResponse(res) {
    if (!res || !res.ok) throw httpError(res ? res.status : 0);
    return res;
  }
  function isUrlAbsolute(url) {
    return /^https?:\/\//i.test(String(url || ''));
  }

  function makeStorage(pluginId) {
    return {
      get(key) {
        const raw = __duoStorageGet(pluginId, String(key));
        if (raw === null || raw === undefined || raw === '') return undefined;
        try { return JSON.parse(raw); } catch (_) { return raw; }
      },
      set(key, val) {
        __duoStorageSet(pluginId, String(key), JSON.stringify(val));
      },
      delete(key) { __duoStorageDel(pluginId, String(key)); },
      clearAll() { __duoStorageClear(pluginId); },
      getAllKeys() {
        try { return JSON.parse(__duoStorageKeys(pluginId)); } catch (_) { return []; }
      }
    };
  }

  const STATIC_PACKAGES = {
    'cheerio': { load: cheerioLoad },
    'htmlparser2': { Parser: HtmlParser2 },
    'dayjs': createDayjs,
    'urlencode': {
      encode: (s) => encodeURIComponent(String(s || '')),
      decode: (s) => decodeURIComponent(String(s || '').replace(/\+/g, ' '))
    },
    '@libs/novelStatus': { NovelStatus },
    '@libs/filterInputs': { FilterTypes },
    '@libs/defaultCover': { defaultCover: '' },
    '@libs/isAbsoluteUrl': { isUrlAbsolute },
    '@libs/fetch': { fetchApi, fetchText, fetchProto, fetchViaWebview: fetchApi },
    '@libs/pluginError': {
      PluginError, createPluginError, httpError, checkResponse,
      isChallengeHtml, assertNoChallenge, isPluginError
    },
    '@libs/utils': { utf8ToBytes, bytesToUtf8 },
    '@libs/aes': { gcm: function() { throw new Error('AES-GCM not implemented in sandbox'); } }
  };

  // --- Plugin Registry & Sandbox Invoker ---
  const loadedPlugins = Object.create(null);

  global.__duoLoadPlugin = function(pluginId, rawCode) {
    const _require = function(pkg) {
      if (pkg === '@libs/storage') {
        const st = makeStorage(pluginId);
        return { storage: st, localStorage: st, sessionStorage: st };
      }
      if (Object.prototype.hasOwnProperty.call(STATIC_PACKAGES, pkg)) {
        return STATIC_PACKAGES[pkg];
      }
      throw new Error('Unsupported plugin package: ' + pkg);
    };
    const mod = { exports: {} };
    const fn = new Function('require', 'module', 'exports', rawCode + '\n;return (module.exports && module.exports.default) || module.exports;');
    const plugin = fn(_require, mod, mod.exports);
    if (!plugin || typeof plugin !== 'object') {
      throw new Error('Plugin did not export a default object');
    }
    loadedPlugins[pluginId] = plugin;
    return JSON.stringify({
      id: plugin.id || pluginId,
      name: plugin.name || pluginId,
      site: plugin.site || '',
      version: plugin.version || '1.0.0',
      hasParsePage: typeof plugin.parsePage === 'function',
      hasFilters: !!(plugin.filters && Object.keys(plugin.filters).length)
    });
  };

  global.__duoInvokePlugin = async function(pluginId, method, argsJson) {
    const plugin = loadedPlugins[pluginId];
    if (!plugin) throw new Error('Plugin not loaded: ' + pluginId);
    if (typeof plugin[method] !== 'function') {
      throw new Error('Plugin ' + pluginId + ' missing method ' + method);
    }
    const args = argsJson ? JSON.parse(argsJson) : [];
    if (method === 'popularNovels') {
      const opts = (args.length >= 2 && args[1] && typeof args[1] === 'object') ? args[1] : {};
      const mergedFilters = {};
      if (plugin.filters && typeof plugin.filters === 'object') {
        for (const [k, def] of Object.entries(plugin.filters)) {
          if (def && typeof def === 'object') {
            let val = def.value;
            if (Array.isArray(val)) val = val.slice();
            else if (val && typeof val === 'object') val = JSON.parse(JSON.stringify(val));
            mergedFilters[k] = { type: def.type, value: val };
          }
        }
      }
      if (opts.filters && typeof opts.filters === 'object') {
        for (const [k, v] of Object.entries(opts.filters)) {
          mergedFilters[k] = v;
        }
      }
      args[0] = Math.max(1, Number(args[0]) || 1);
      args[1] = {
        showLatestNovels: !!opts.showLatestNovels,
        filters: mergedFilters
      };
    }
    const result = await plugin[method].apply(plugin, args);
    return JSON.stringify(result === undefined ? null : result);
  };

  global.__duoUnloadPlugin = function(pluginId) {
    delete loadedPlugins[pluginId];
  };
})(globalThis);
)DUOJS";

} // namespace

const char *lnReaderRuntimeShimsJs() {
    return kLnReaderShimsJs;
}

} // namespace duoread
