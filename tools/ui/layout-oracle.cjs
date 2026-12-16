#!/usr/bin/env node
// tools/ui/layout-oracle.cjs: real Chromium as the oracle of funkgui::ui's flexbox (fg.ui.layout, v0.29.0).
//
// Regenerate the test's data (from the repository root; needs node and Playwright's Chromium, nothing else):
//
//   node tools/ui/layout-oracle.cjs tools/ui/layout-cases.cjs > test/unit/ui_layout_cases.h
//
// The input is a table of test trees: a .cjs module exporting an array, or a .json file holding one. Each case is
// { name, w, h, tree }: w × h is the available space (the root's containing block), and a node is either a style
// string (a leaf) or [style, child, child, …]. A style string is space-separated tokens of funkgui::ui's vocabulary,
// which this file turns into CSS and test/unit/ui_layout.cpp turns into fluent setter calls (the same table, twice):
//
//   row col rowrev colrev | wrap wraprev nowrap | none (display) | abs | ovh ovs ovxs ovys (overflow)
//   grow:N shrink:N basis:L aspect:N | items:A self:A content:A justify:A (A: start center end stretch auto
//   between around evenly) | gap:L gapx:L gapy:L | w h minw maxw minh maxh :L | m mt mr mb ml mx my :L
//   p pt pr pb pl px py :L | b bt br bb bl :N (border px) | top right bottom left :L
//   text:W,W,W… lh:N    a measured leaf standing in for text: words W px wide, lines N px high (10 by default),
//                       greedy wrapping at spaces; rendered as inline-blocks in a font-size:0 block
//
// L is a number (px), N% (percent) or auto. Every element is `display:flex; box-sizing:border-box; position:relative`
// (absolute with `abs`), with 0-width solid borders, no scrollbars (scrollbar-width:none: funkgui reserves no gutter)
// and margin 0, inside a w × h block (a flow-root: no margin collapses through it). The output header lists, per node in depth-first order, the parent, the style
// string, and Chromium's border-box rectangle (getBoundingClientRect relative to the w × h block), NaN for a node
// that is not displayed; and for a node with overflow other than visible its scrollWidth/scrollHeight (integers:
// Chromium rounds them), else -1.

'use strict';
const path = require('path');
const { chromium } = require('playwright');

function len(v) {
  if (v === 'auto') return 'auto';
  if (v.endsWith('%')) return v;
  return v + 'px';
}

const alignCss = {
  start: 'flex-start', end: 'flex-end', center: 'center', stretch: 'stretch', baseline: 'baseline', auto: 'auto',
  between: 'space-between', around: 'space-around', evenly: 'space-evenly',
};

function css(style) {
  const out = ['box-sizing:border-box', 'margin:0', 'border:0 solid black', 'scrollbar-width:none', 'min-width:auto'];
  let display = 'flex', position = 'relative', text = null, lh = 10;
  for (const tok of style.split(/\s+/).filter(Boolean)) {
    const i = tok.indexOf(':');
    const k = i < 0 ? tok : tok.slice(0, i), v = i < 0 ? null : tok.slice(i + 1);
    switch (k) {
      case 'row': out.push('flex-direction:row'); break;
      case 'col': out.push('flex-direction:column'); break;
      case 'rowrev': out.push('flex-direction:row-reverse'); break;
      case 'colrev': out.push('flex-direction:column-reverse'); break;
      case 'wrap': out.push('flex-wrap:wrap'); break;
      case 'wraprev': out.push('flex-wrap:wrap-reverse'); break;
      case 'nowrap': out.push('flex-wrap:nowrap'); break;
      case 'none': display = 'none'; break;
      case 'abs': position = 'absolute'; break;
      case 'ovh': out.push('overflow:hidden'); break;
      case 'ovs': out.push('overflow:scroll'); break;
      case 'ovxs': out.push('overflow-x:scroll'); break;
      case 'ovys': out.push('overflow-y:scroll'); break;
      case 'grow': out.push('flex-grow:' + v); break;
      case 'shrink': out.push('flex-shrink:' + v); break;
      case 'basis': out.push('flex-basis:' + len(v)); break;
      case 'aspect': out.push('aspect-ratio:' + v); break;
      case 'items': out.push('align-items:' + alignCss[v]); break;
      case 'self': out.push('align-self:' + alignCss[v]); break;
      case 'content': out.push('align-content:' + alignCss[v]); break;
      case 'justify': out.push('justify-content:' + alignCss[v]); break;
      case 'gap': out.push('gap:' + len(v)); break;
      case 'gapx': out.push('column-gap:' + len(v)); break;
      case 'gapy': out.push('row-gap:' + len(v)); break;
      case 'w': out.push('width:' + len(v)); break;
      case 'h': out.push('height:' + len(v)); break;
      case 'minw': out.push('min-width:' + len(v)); break;
      case 'maxw': out.push('max-width:' + (v === 'auto' ? 'none' : len(v))); break;
      case 'minh': out.push('min-height:' + len(v)); break;
      case 'maxh': out.push('max-height:' + (v === 'auto' ? 'none' : len(v))); break;
      case 'm': out.push('margin:' + len(v)); break;
      case 'mt': out.push('margin-top:' + len(v)); break;
      case 'mr': out.push('margin-right:' + len(v)); break;
      case 'mb': out.push('margin-bottom:' + len(v)); break;
      case 'ml': out.push('margin-left:' + len(v)); break;
      case 'mx': out.push('margin-left:' + len(v), 'margin-right:' + len(v)); break;
      case 'my': out.push('margin-top:' + len(v), 'margin-bottom:' + len(v)); break;
      case 'p': out.push('padding:' + len(v)); break;
      case 'pt': out.push('padding-top:' + len(v)); break;
      case 'pr': out.push('padding-right:' + len(v)); break;
      case 'pb': out.push('padding-bottom:' + len(v)); break;
      case 'pl': out.push('padding-left:' + len(v)); break;
      case 'px': out.push('padding-left:' + len(v), 'padding-right:' + len(v)); break;
      case 'py': out.push('padding-top:' + len(v), 'padding-bottom:' + len(v)); break;
      case 'b': out.push('border-width:' + v + 'px'); break;
      case 'bt': out.push('border-top-width:' + v + 'px'); break;
      case 'br': out.push('border-right-width:' + v + 'px'); break;
      case 'bb': out.push('border-bottom-width:' + v + 'px'); break;
      case 'bl': out.push('border-left-width:' + v + 'px'); break;
      case 'top': case 'right': case 'bottom': case 'left': out.push(k + ':' + len(v)); break;
      case 'text': text = v.split(',').map(Number); break;
      case 'lh': lh = Number(v); break;
      default: throw new Error('unknown token ' + tok);
    }
  }
  if (text) display = display === 'none' ? 'none' : 'block';
  out.unshift('display:' + display, 'position:' + position);
  if (text) out.push('font-size:0', 'line-height:0');
  return { css: out.join(';'), text, lh };
}

// Flattens a tree depth-first: [{ parent, style }], and builds its HTML.
function flatten(tree) {
  const nodes = [];
  function walk(node, parent) {
    const style = Array.isArray(node) ? node[0] : node;
    const kids = Array.isArray(node) ? node.slice(1) : [];
    const id = nodes.length;
    nodes.push({ parent, style });
    const c = css(style);
    let inner = '';
    if (c.text) {
      if (kids.length) throw new Error('a text leaf has no children');
      inner = c.text.map(w => `<span style="display:inline-block;vertical-align:top;width:${w}px;height:${c.lh}px"></span>`).join(' ');
    }
    for (const k of kids) inner += walk(k, id);
    return `<div data-n="${id}" style="${c.css}">${inner}</div>`;
  }
  const html = walk(tree, -1);
  return { nodes, html };
}

function num(v) {
  if (v === null || v === undefined || Number.isNaN(v)) return 'kNaN';
  const s = String(Math.round(v * 1e6) / 1e6);
  return s.includes('.') || s.includes('e') ? s + 'f' : s + '.0f';
}

function cstr(s) { return '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"') + '"'; }

async function main() {
  const input = process.argv[2];
  if (!input) { console.error('usage: layout-oracle.cjs <cases.cjs|cases.json>'); process.exit(2); }
  const cases = input.endsWith('.json') ? JSON.parse(require('fs').readFileSync(input, 'utf8'))
                                        : require(path.resolve(input));
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const rows = [], caseRows = [];
  const names = new Set();
  for (const c of cases) {
    if (names.has(c.name)) throw new Error('duplicate case ' + c.name);
    if (!/^[a-z0-9][a-z0-9._-]{0,100}$/.test(c.name)) throw new Error('case name is not a spec key: ' + c.name);
    names.add(c.name);
    const { nodes, html } = flatten(c.tree);
    await page.setContent(`<!DOCTYPE html><html><body style="margin:0"><div id="cb" style="display:flow-root;position:relative;`
      + `width:${c.w}px;height:${c.h}px">${html}</div></body></html>`);
    const got = await page.evaluate((n) => {
      const cb = document.getElementById('cb').getBoundingClientRect();
      const out = [];
      for (let i = 0; i < n; ++i) {
        const e = document.querySelector(`[data-n="${i}"]`);
        let shown = true;
        for (let a = e; a && a.id !== 'cb'; a = a.parentElement) if (getComputedStyle(a).display === 'none') shown = false;
        const r = e.getBoundingClientRect();
        const cs = getComputedStyle(e);
        const scroll = cs.overflowX !== 'visible' || cs.overflowY !== 'visible';
        out.push(shown ? [r.left - cb.left, r.top - cb.top, r.width, r.height,
                          scroll ? e.scrollWidth : -1, scroll ? e.scrollHeight : -1]
                       : null);
      }
      return out;
    }, nodes.length);
    caseRows.push(`    { ${cstr(c.name)}, ${num(c.w)}, ${num(c.h)}, ${rows.length}, ${nodes.length} },`);
    nodes.forEach((n, i) => {
      const g = got[i];
      const r = g ? g.map(num) : ['kNaN', 'kNaN', 'kNaN', 'kNaN', '-1.0f', '-1.0f'];
      rows.push(`    { ${n.parent}, ${cstr(n.style)}, ${r.join(', ')} },`);
    });
  }
  await browser.close();
  const ver = browser.version ? browser.version() : '';
  process.stdout.write(`#pragma once

// GENERATED by tools/ui/layout-oracle.cjs from tools/ui/layout-cases.cjs; do not edit. Regenerate with
//   node tools/ui/layout-oracle.cjs tools/ui/layout-cases.cjs > test/unit/ui_layout_cases.h
// Chromium ${ver}: ${cases.length} trees, ${rows.length} nodes. Rectangles are border boxes relative to the case's w × h block;
// NaN: not displayed. sw/sh: scrollWidth/scrollHeight of a node whose overflow is not visible (Chromium's integers),
// else -1.

#include <limits>

namespace ui_layout_cases
{
    inline constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

    struct Node { int parent; const char* style; float x, y, w, h, sw, sh; };
    struct Case { const char* name; float w, h; int first, count; };

    inline constexpr Node kNodes[] = {
${rows.join('\n')}
    };

    inline constexpr Case kCases[] = {
${caseRows.join('\n')}
    };
}
`);
}

main().catch(e => { console.error(e); process.exit(1); });
