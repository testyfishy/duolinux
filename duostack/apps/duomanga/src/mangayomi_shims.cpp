#include "mangayomi_shims.h"

namespace duomanga {

namespace {

const char kMangayomiShimsJs[] = R"DUOMJS(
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
  if (typeof global.console === 'undefined') {
    global.console = { log: function(){}, warn: function(){}, error: function(){}, debug: function(){} };
  }
  if (typeof global.setTimeout !== 'function') {
    global.setTimeout = function(fn) { try { fn(); } catch (_) {} return 1; };
    global.clearTimeout = function() {};
  }

  // --- URLSearchParams / URL ---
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
        for (const k of Object.keys(init)) this._entries.push([String(k), String(init[k])]);
      }
    }
    append(k, v) { this._entries.push([String(k), String(v)]); }
    set(k, v) {
      const ks = String(k);
      this._entries = this._entries.filter(p => p[0] !== ks);
      this._entries.push([ks, String(v)]);
    }
    get(k) { const p = this._entries.find(e => e[0] === String(k)); return p ? p[1] : null; }
    has(k) { return this._entries.some(e => e[0] === String(k)); }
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
        else full = b.origin + b.pathname.replace(/[^/]*$/, '') + full;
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
    get search() { const s = this.searchParams.toString(); return s ? ('?' + s) : ''; }
    set search(v) { this._search = String(v || ''); this.searchParams = new global.URLSearchParams(this._search); }
    get href() { return this.origin + this.pathname + this.search + this.hash; }
    toString() { return this.href; }
  }
  if (typeof global.URL === 'undefined') global.URL = URLPoly;

  // --- HTML Entities & Lightweight HTML5 DOM + CSS Selector Engine ---
  const NAMED_ENTITIES = {
    amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00a0',
    mdash: '\u2014', ndash: '\u2013', hellip: '\u2026', lsquo: '\u2018',
    rsquo: '\u2019', ldquo: '\u201c', rdquo: '\u201d', copy: '\u00a9',
    reg: '\u00ae', trade: '\u2122', bull: '\u2022', middot: '\u00b7'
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

  function buildDomTree(html) {
    const s = String(html || '');
    const root = { type: 'root', name: 'root', attribs: Object.create(null), children: [], parent: null };
    const stack = [root];
    const autoClosePairs = {
      p: new Set(['p', 'div', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'ul', 'ol', 'li', 'blockquote', 'section', 'article', 'table']),
      li: new Set(['li']),
      tr: new Set(['tr']),
      td: new Set(['td', 'th']),
      th: new Set(['td', 'th'])
    };
    const pushText = (txt) => {
      if (!txt) return;
      const p = stack[stack.length - 1];
      p.children.push({ type: 'text', data: txt, parent: p });
    };
    let i = 0;
    const len = s.length;
    while (i < len) {
      const lt = s.indexOf('<', i);
      if (lt < 0) { pushText(decodeEntities(s.slice(i))); break; }
      if (lt > i) pushText(decodeEntities(s.slice(i, lt)));
      if (s.startsWith('<!--', lt)) {
        const end = s.indexOf('-->', lt + 4);
        i = end < 0 ? len : end + 3;
        continue;
      }
      if (s.startsWith('<![CDATA[', lt)) {
        const end = s.indexOf(']]>', lt + 9);
        pushText(s.slice(lt + 9, end < 0 ? len : end));
        i = end < 0 ? len : end + 3;
        continue;
      }
      if (s[lt + 1] === '!' || s[lt + 1] === '?') {
        const gt = s.indexOf('>', lt + 2);
        i = gt < 0 ? len : gt + 1;
        continue;
      }
      let gt = lt + 1;
      let quote = '';
      while (gt < len) {
        const ch = s[gt];
        if (quote) { if (ch === quote) quote = ''; }
        else { if (ch === '"' || ch === "'") quote = ch; else if (ch === '>') break; }
        gt++;
      }
      if (gt >= len) { pushText(decodeEntities(s.slice(lt))); break; }
      const inside = s.slice(lt + 1, gt).trim();
      i = gt + 1;
      if (!inside) continue;
      if (inside[0] === '/') {
        const closeName = inside.slice(1).trim().split(/\s+/)[0].toLowerCase();
        if (closeName && !VOID_TAGS.has(closeName)) {
          for (let k = stack.length - 1; k >= 1; k--) {
            if (stack[k].name === closeName) { stack.length = k; break; }
          }
        }
        continue;
      }
      const selfClose = inside.endsWith('/');
      const cleanInside = selfClose ? inside.slice(0, -1).trim() : inside;
      const sp = cleanInside.search(/\s/);
      const tagName = (sp < 0 ? cleanInside : cleanInside.slice(0, sp)).toLowerCase();
      if (!tagName || !/^[a-z0-9:_-]+$/.test(tagName)) { pushText('<' + inside + '>'); continue; }
      const attribs = parseAttributes(sp < 0 ? '' : cleanInside.slice(sp + 1));
      const cur = stack[stack.length - 1];
      if (cur && cur.type === 'tag' && autoClosePairs[cur.name] && autoClosePairs[cur.name].has(tagName)) {
        stack.pop();
      }
      const parent = stack[stack.length - 1];
      const node = { type: 'tag', name: tagName, attribs, children: [], parent };
      parent.children.push(node);
      if (!selfClose && !VOID_TAGS.has(tagName)) {
        stack.push(node);
        if (RAW_TEXT_TAGS.has(tagName)) {
          const closeRe = new RegExp('</\\s*' + tagName + '\\s*>', 'i');
          const mClose = closeRe.exec(s.slice(i));
          if (mClose) {
            const rawText = s.slice(i, i + mClose.index);
            if (rawText) node.children.push({ type: 'text', data: rawText, parent: node });
            stack.pop();
            i = i + mClose.index + mClose[0].length;
          }
        }
      }
    }
    return root;
  }

  function nodeText(node) {
    if (!node) return '';
    if (node.type === 'text') return node.data || '';
    if (!node.children || !node.children.length) return '';
    let s = '';
    for (const ch of node.children) s += nodeText(ch);
    return s;
  }
  function renderNode(node) {
    if (!node) return '';
    if (node.type === 'text') return escapeHtmlText(node.data || '');
    if (node.type === 'root') return node.children.map(renderNode).join('');
    let out = '<' + node.name;
    for (const k of Object.keys(node.attribs || {})) {
      out += ' ' + k + '="' + escapeHtmlAttr(node.attribs[k]) + '"';
    }
    if (VOID_TAGS.has(node.name)) return out + '>';
    out += '>';
    for (const ch of (node.children || [])) out += renderNode(ch);
    return out + '</' + node.name + '>';
  }
  function renderInnerHtml(node) {
    return (node && node.children) ? node.children.map(renderNode).join('') : '';
  }
  function elementSiblings(node) {
    if (!node || !node.parent) return [];
    return node.parent.children.filter(c => c.type === 'tag');
  }

  // --- CSS Selector Engine ---
  function splitTopLevel(sel, sepChar) {
    const parts = [];
    let cur = '', dp = 0, db = 0, q = '';
    for (let i = 0; i < sel.length; i++) {
      const ch = sel[i];
      if (q) { cur += ch; if (ch === q && sel[i - 1] !== '\\') q = ''; continue; }
      if (ch === '"' || ch === "'") { q = ch; cur += ch; continue; }
      if (ch === '(') dp++;
      else if (ch === ')') dp = Math.max(0, dp - 1);
      else if (ch === '[') db++;
      else if (ch === ']') db = Math.max(0, db - 1);
      if (dp === 0 && db === 0 && ch === sepChar) { parts.push(cur.trim()); cur = ''; }
      else cur += ch;
    }
    if (cur.trim()) parts.push(cur.trim());
    return parts;
  }

  function tokenizeSelector(sel) {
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
      const start = i;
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
        if ((node.attribs.id || '') !== simple.slice(start, i)) return false;
      } else if (ch === '.') {
        const start = ++i;
        while (i < n && !/[.#:\[\s]/.test(simple[i])) i++;
        const cls = simple.slice(start, i);
        if (!(node.attribs['class'] || '').split(/\s+/).includes(cls)) return false;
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
        if (simple[i] === ':') i++;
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
          if (elementSiblings(node)[0] !== node) return false;
        } else if (pseudo === 'last-child') {
          const sibs = elementSiblings(node);
          if (sibs[sibs.length - 1] !== node) return false;
        } else if (pseudo === 'nth-child') {
          const idx1 = elementSiblings(node).indexOf(node) + 1;
          const a = arg.toLowerCase();
          if (a === 'odd') { if (idx1 % 2 !== 1) return false; }
          else if (a === 'even') { if (idx1 % 2 !== 0) return false; }
          else if (/^\d+$/.test(a)) { if (idx1 !== parseInt(a, 10)) return false; }
        } else if (pseudo === 'empty') {
          if (node.children && node.children.length > 0) return false;
        }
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
    if (comb === '>') return !!node.parent && matchTokenChain(node.parent, tokens, idx - 1);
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
        if (ch.type === 'tag') { out.push(ch); visit(ch); }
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
      const lastRaw = tokens[tokens.length - 1].simple;
      const lastClean = stripCollectionPseudos(lastRaw);
      const cleanTokens = tokens.map((t, idx) => idx === tokens.length - 1 ? { comb: t.comb, simple: lastClean } : t);
      let matched = [];
      for (const tag of allTags) {
        if (matchTokenChain(tag, cleanTokens, cleanTokens.length - 1)) matched.push(tag);
      }
      matched = applyCollectionPseudo(matched, lastRaw);
      for (const m of matched) {
        if (!seen.has(m)) { seen.add(m); out.push(m); }
      }
    }
    return out;
  }

  // --- Mangayomi Element & Document API (Jsoup-compatible, Native C++ DOM accelerated with JS fallback) ---
  const JS_ONLY_PSEUDO_RE = /:(?:eq|gt|lt|has)\(|:(?:first|last)(?![a-zA-Z0-9_-])/i;
  function canUseNativeDom(css) {
    return typeof global.__duoDomQuery === 'function' && !!css && !JS_ONLY_PSEUDO_RE.test(String(css));
  }

  class Element {
    constructor(node, nativeMatch, nativeHtml) {
      this._node = node || null;
      this._nativeMatch = nativeMatch || null;
      this._nativeHtml = (nativeHtml !== undefined) ? nativeHtml : (nativeMatch ? (nativeMatch.html || '') : null);
    }
    _ensureJsNode() {
      if (this._node) return this._node;
      if (this._nativeMatch) {
        const tree = buildDomTree(this._nativeMatch.outerHtml || '');
        this._node = (tree.children && tree.children.length) ? tree.children[0] : tree;
      } else if (this._nativeHtml !== null) {
        this._node = buildDomTree(this._nativeHtml);
      }
      return this._node;
    }
    get text() {
      if (this._nativeMatch) return String(this._nativeMatch.text || '').trim();
      return nodeText(this._ensureJsNode()).trim();
    }
    get innerHtml() {
      if (this._nativeMatch) return String(this._nativeMatch.html || '');
      if (this._nativeHtml !== null && !this._node) return String(this._nativeHtml);
      return renderInnerHtml(this._ensureJsNode());
    }
    get outerHtml() {
      if (this._nativeMatch) return String(this._nativeMatch.outerHtml || '');
      if (this._nativeHtml !== null && !this._node) return String(this._nativeHtml);
      return renderNode(this._ensureJsNode());
    }
    get className() { return this.attr('class'); }
    get id() { return this.attr('id'); }
    get tagName() {
      if (this._nativeMatch) return String(this._nativeMatch.tag || '');
      const n = this._ensureJsNode();
      return (n && n.name) || '';
    }
    get getHref() { return this.attr('href'); }
    get getSrc() { return this.attr('src') || this.attr('data-src') || this.attr('data-lazy-src') || this.attr('data-original') || ''; }
    get getImg() {
      if (this.tagName === 'img') return this.getSrc;
      const img = this.selectFirst('img');
      return img ? img.getSrc : '';
    }
    get children() {
      const n = this._ensureJsNode();
      if (!n || !n.children) return [];
      return n.children.filter(c => c.type === 'tag').map(c => new Element(c));
    }
    get parent() {
      const n = this._ensureJsNode();
      return (n && n.parent && n.parent.type === 'tag') ? new Element(n.parent) : null;
    }
    get nextElementSibling() {
      const n = this._ensureJsNode();
      const sibs = elementSiblings(n);
      const idx = sibs.indexOf(n);
      return (idx >= 0 && idx + 1 < sibs.length) ? new Element(sibs[idx + 1]) : null;
    }
    get previousElementSibling() {
      const n = this._ensureJsNode();
      const sibs = elementSiblings(n);
      const idx = sibs.indexOf(n);
      return (idx > 0) ? new Element(sibs[idx - 1]) : null;
    }
    attr(name) {
      const key = String(name).toLowerCase();
      if (this._nativeMatch && this._nativeMatch.attrs) {
        const v = this._nativeMatch.attrs[key];
        return v === undefined ? '' : String(v);
      }
      const n = this._ensureJsNode();
      if (!n || !n.attribs) return '';
      const v = n.attribs[key];
      return v === undefined ? '' : String(v);
    }
    hasAttr(name) {
      const key = String(name).toLowerCase();
      if (this._nativeMatch && this._nativeMatch.attrs) {
        return Object.prototype.hasOwnProperty.call(this._nativeMatch.attrs, key);
      }
      const n = this._ensureJsNode();
      return !!(n && n.attribs && Object.prototype.hasOwnProperty.call(n.attribs, key));
    }
    select(css) {
      if (canUseNativeDom(css) && this._nativeHtml !== null) {
        const res = global.__duoDomQuery(this._nativeHtml, String(css));
        if (Array.isArray(res)) {
          return res.map(m => new Element(null, m, m.html || ''));
        }
      }
      return queryDescendants([this._ensureJsNode()], css).map(n => new Element(n));
    }
    selectFirst(css) {
      if (canUseNativeDom(css) && this._nativeHtml !== null) {
        const res = global.__duoDomQuery(this._nativeHtml, String(css));
        if (Array.isArray(res)) {
          return res.length ? new Element(null, res[0], res[0].html || '') : null;
        }
      }
      const found = queryDescendants([this._ensureJsNode()], css);
      return found.length ? new Element(found[0]) : null;
    }
    getElementsByTagName(tag) { return this.select(String(tag)); }
    getElementsByClassName(cls) { return this.select('.' + String(cls).trim().replace(/\s+/g, '.')); }
    getElementById(id) { return this.selectFirst('#' + String(id)); }
  }

  class Document extends Element {
    constructor(html) {
      const raw = String(html || '');
      if (typeof global.__duoDomQuery === 'function') {
        super(null, null, raw);
      } else {
        super(buildDomTree(raw), null, null);
      }
    }
  }
  global.Element = Element;
  global.Document = Document;
  global.__duoDomEngine = (typeof global.__duoDomQuery === 'function') ? 'native-cpp' : 'js-fallback';
  global.__duoJsDomQueryFallback = function(html, css) {
    const root = buildDomTree(html || '');
    return queryDescendants([root], css).map(n => ({
      tag: n.name || '',
      text: nodeText(n).trim(),
      attrs: n.attribs || {}
    }));
  };

  // --- Cheerio compatibility (optional for JS plugins that use cheerio) ---
  function cheerioLoad(html) {
    const root = buildDomTree(html || '');
    class Cheerio {
      constructor(nodes) {
        const list = Array.isArray(nodes) ? nodes.filter(Boolean) : (nodes ? [nodes] : []);
        this.length = list.length;
        for (let i = 0; i < list.length; i++) this[i] = list[i];
      }
      _nodes() { const a = []; for (let i = 0; i < this.length; i++) a.push(this[i]); return a; }
      find(sel) { return new Cheerio(queryDescendants(this._nodes(), sel)); }
      first() { return new Cheerio(this.length ? [this[0]] : []); }
      last() { return new Cheerio(this.length ? [this[this.length - 1]] : []); }
      eq(i) { const idx = i < 0 ? this.length + i : i; return new Cheerio(idx >= 0 && idx < this.length ? [this[idx]] : []); }
      text() { return this._nodes().map(nodeText).join(''); }
      html() { return this.length ? renderInnerHtml(this[0]) : null; }
      attr(name) {
        if (!this.length || !this[0].attribs) return undefined;
        return this[0].attribs[String(name).toLowerCase()];
      }
      each(cb) { for (let i = 0; i < this.length; i++) { if (cb.call(this[i], i, this[i]) === false) break; } return this; }
      map(cb) { const r = []; for (let i = 0; i < this.length; i++) r.push(cb.call(this[i], i, this[i])); return { get: () => r }; }
    }
    function $(sel, ctx) {
      if (!sel) return new Cheerio([]);
      if (typeof sel === 'string') {
        const roots = ctx ? (ctx instanceof Cheerio ? ctx._nodes() : [ctx]) : [root];
        return new Cheerio(queryDescendants(roots, sel));
      }
      if (sel instanceof Cheerio) return sel;
      return new Cheerio([sel]);
    }
    $.html = () => renderInnerHtml(root);
    return $;
  }
  global.cheerio = { load: cheerioLoad };

  // --- Mangayomi Client (HTTP bridged synchronously to native Qt QNetworkAccessManager) ---
  function doNativeHttp(method, url, headers, body) {
    const hdrObj = (headers && typeof headers === 'object') ? headers : {};
    let bodyStr = '';
    if (body !== undefined && body !== null) {
      bodyStr = (typeof body === 'string') ? body : JSON.stringify(body);
    }
    const raw = global.__duoHttpFetch(String(url), String(method || 'GET'), JSON.stringify(hdrObj), bodyStr);
    const parsed = JSON.parse(raw);
    return {
      ok: !!parsed.ok,
      statusCode: parsed.status || 0,
      status: parsed.status || 0,
      statusText: parsed.statusText || '',
      body: parsed.body || '',
      headers: parsed.headers || {},
      request: { url: parsed.url || String(url) },
      text() { return Promise.resolve(this.body); },
      json() { return Promise.resolve(JSON.parse(this.body)); }
    };
  }

  class Client {
    constructor(opts) {
      this._opts = opts || {};
    }
    get(url, headers) { return doNativeHttp('GET', url, headers, null); }
    post(url, headers, body) { return doNativeHttp('POST', url, headers, body); }
    put(url, headers, body) { return doNativeHttp('PUT', url, headers, body); }
    delete(url, headers) { return doNativeHttp('DELETE', url, headers, null); }
    head(url, headers) { return doNativeHttp('HEAD', url, headers, null); }
  }
  global.Client = Client;

  global.fetch = function(url, init) {
    const o = init || {};
    const res = doNativeHttp(o.method || 'GET', url, o.headers || {}, o.body);
    return Promise.resolve(res);
  };

  // --- SharedPreferences (per-library, per-extension JSON prefs) ---
  let activeExtKey = '__global__';
  class SharedPreferences {
    get(key) {
      const raw = global.__duoPrefsGet(activeExtKey, String(key));
      if (raw === null || raw === undefined) return '';
      try { return JSON.parse(raw); } catch (_) { return raw; }
    }
    set(key, val) {
      global.__duoPrefsSet(activeExtKey, String(key), JSON.stringify(val));
    }
    remove(key) {
      global.__duoPrefsDel(activeExtKey, String(key));
    }
  }
  global.SharedPreferences = SharedPreferences;

  // --- MProvider Base Class ---
  class MProvider {
    constructor(source) {
      this.source = source || {};
    }
    getHeaders(url) { return {}; }
    getPopular(page) { return { list: [], hasNextPage: false }; }
    getLatestUpdates(page) { return { list: [], hasNextPage: false }; }
    search(query, page, filters) { return { list: [], hasNextPage: false }; }
    getDetail(url) { return { name: '', chapters: [] }; }
    getPageList(url) { return []; }
    getFilterList() { return []; }
  }
  global.MProvider = MProvider;

  // --- Extension Registry & Invocation Harness ---
  const loadedExts = Object.create(null);

  function duoRequire(name) {
    if (name === 'cheerio') return global.cheerio;
    return {};
  }

  global.__duoLoadMangaExt = function(vmKey, code, sourceMetaJson) {
    activeExtKey = vmKey;
    const sourceMeta = sourceMetaJson ? JSON.parse(sourceMetaJson) : {};
    const mod = { exports: {} };
    // Wrap extension code so top-level `class DefaultExtension extends MProvider` and optional `mangayomiSources` are captured cleanly.
    const wrapped =
      '(function(module, exports, require, MProvider, Client, Document, Element, SharedPreferences, cheerio, fetch) {\n' +
      code + '\n' +
      ';\n' +
      'var __extCtor = (typeof DefaultExtension !== "undefined") ? DefaultExtension : (module.exports && (module.exports.default || module.exports));\n' +
      'var __srcMeta = (typeof mangayomiSources !== "undefined" && Array.isArray(mangayomiSources) && mangayomiSources.length) ? mangayomiSources[0] : null;\n' +
      'return { ctor: __extCtor, srcMeta: __srcMeta };\n' +
      '})';
    const factory = (0, eval)(wrapped);
    const out = factory(mod, mod.exports, duoRequire, MProvider, Client, Document, Element, SharedPreferences, global.cheerio, global.fetch);
    let inst = null;
    if (typeof out.ctor === 'function') {
      inst = new out.ctor();
    } else if (out.ctor && typeof out.ctor === 'object') {
      inst = out.ctor;
    }
    if (!inst || (typeof inst.getPopular !== 'function' && typeof inst.search !== 'function' && typeof inst.getDetail !== 'function')) {
      throw new Error('Extension did not define DefaultExtension extending MProvider');
    }
    const mergedSource = Object.assign({}, out.srcMeta || {}, sourceMeta || {}, inst.source || {});
    inst.source = mergedSource;
    loadedExts[vmKey] = inst;
    return JSON.stringify({
      id: mergedSource.id || '',
      name: mergedSource.name || '',
      baseUrl: mergedSource.baseUrl || '',
      lang: mergedSource.lang || ''
    });
  };

  global.__duoUnloadMangaExt = function(vmKey) {
    delete loadedExts[vmKey];
  };

  global.__duoPendingDone = false;
  global.__duoPendingResult = '';
  global.__duoPendingError = '';

  global.__duoInvokeMangaExt = function(vmKey, methodName, argsJson) {
    global.__duoPendingDone = false;
    global.__duoPendingResult = '';
    global.__duoPendingError = '';
    activeExtKey = vmKey;

    const inst = loadedExts[vmKey];
    if (!inst) {
      global.__duoPendingError = 'Extension not loaded: ' + vmKey;
      global.__duoPendingDone = true;
      return;
    }
    const fn = inst[methodName];
    if (typeof fn !== 'function') {
      global.__duoPendingError = 'Method not found on extension: ' + methodName;
      global.__duoPendingDone = true;
      return;
    }
    const args = argsJson ? JSON.parse(argsJson) : [];
    try {
      const ret = fn.apply(inst, args);
      Promise.resolve(ret).then(
        (val) => {
          try {
            global.__duoPendingResult = JSON.stringify(val === undefined ? null : val);
          } catch (serErr) {
            global.__duoPendingError = 'Serialization error: ' + String(serErr);
          }
          global.__duoPendingDone = true;
        },
        (err) => {
          global.__duoPendingError = (err && err.message) ? String(err.message) : String(err);
          global.__duoPendingDone = true;
        }
      );
    } catch (syncErr) {
      global.__duoPendingError = (syncErr && syncErr.message) ? String(syncErr.message) : String(syncErr);
      global.__duoPendingDone = true;
    }
  };

})(globalThis);
)DUOMJS";

} // namespace

const char *mangayomiRuntimeShimsJs() {
    return kMangayomiShimsJs;
}

} // namespace duomanga
