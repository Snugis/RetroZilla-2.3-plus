# RetroZilla 2.3-plus

Ready-to-run build of this fork: RetroZilla 2.3 (Gecko 1.8.1.24 / SpiderMonkey 1.7) with backported
ES5/ES6, DOM4/HTML5 and CSS3 web-platform APIs.

**Download:** `RetroZilla-2.3-plus-win32.zip` (unpack, then run `retrozilla.exe`; no installer,
the profile is created in `%APPDATA%\RetroZilla` on first start).

SHA-256 of the zip: `7BB23134141F86ABCF565DB14EB593DE0E9219675468C110D9EB66039270F4A4`

## What is in this build

**JavaScript (SpiderMonkey 1.7)**

* native `JSON` (`parse`/`stringify`, `toJSON`, replacer, reviver); nesting deeper than 3000
  levels raises an error instead of crashing
* `String.prototype.trim`, `Array.isArray`, `Object.keys`, `Function.prototype.bind`
* `Object.defineProperty` / `defineProperties` / `create` / `getPrototypeOf` / `getOwnPropertyNames` /
  `getOwnPropertyDescriptor` / `preventExtensions` / `isExtensible` / `freeze` / `seal` / `assign`
* ES6 library methods on `Array`, `String`, `Number`, `Math`, `Date`
* `let` (block scoping, contextual keyword), optional `catch` binding
* template literals, arrow functions with lexical `this`, object literal shorthand
  (`{a, b}` and `{f(x){...}}`), default parameter values, destructuring of parameters (also in
  arrow functions) with defaults (`({a = 1, b: [c] = []} = {}) => ...`). A `toString()` of a
  function mixing both prints the checks for plain defaults in the body
* `??`, optional chaining (`a?.b`, `a?.[k]`, `f?.()`) and `for…of` over arrays, strings,
  array-likes (`NodeList`), `Map` / `Set` and other objects with an iterator; `const` in a loop
  head is a binding of the loop. Each iteration of a `for (let …)` loop has its own binding, so
  closures keep the value of their iteration. In scripts of web pages (`http`, `https`, `file`) a
  `const` inside a nested block is scoped to that block, like `let`; the browser's own scripts keep
  the old function-wide `const`. Assigning to a `const` is ignored, not a TypeError, and leaving a
  `for…of` early does not call the iterator's `return()`
* spread in array literals, calls, `new` and object literals, rest parameters and rest in array and
  object destructuring; `toString()` shows a rest parameter as a `var` taken from `arguments`
* `class` declarations and expressions with `extends` and `super`, static members, getters and
  setters, computed names, instance and static fields, subclasses of `Error`. Not as in the
  standard: `this` before `super()` is not a ReferenceError; a subclass of `Array` takes the
  constructor arguments and has array methods, but is not a real array (`length` does not follow
  `a[i] = v`, `Array.isArray` is false); private `#` members are not supported; `toString()` of a
  class prints only its constructor
* `async` functions, arrows and methods with `await`, built on generators and the page's
  `Promise`. No `for await` and no top-level `await`
* ES3/ES5 conformance fixes found with Acid3: array literal elisions are real holes
  (`1 in ['a', , 'c']` is false, the length still counts them), `Number.prototype.toString(undefined)`
  uses base 10 and an out-of-range radix throws `RangeError`, a `\uXXXX` escape that does not
  produce an identifier character inside an identifier is a SyntaxError, the value of
  `a.length = v` is `v` (not the number the length setter wrote back), and a function's
  `prototype` inherits from `Object.prototype` even for functions created inside functions

**DOM / Web APIs**

* `getElementsByClassName`, `classList` (`add`/`remove`/`contains`/`toggle`/`replace`)
* `document.head`, Selectors API (`querySelector`, `querySelectorAll`, `matches`) and `closest()`
* `children`, `firstElementChild`, `lastElementChild`, `previousElementSibling`,
  `nextElementSibling`, `childElementCount`
* `document.createElement('div').dataset`, `Node.contains()`
* `append` / `prepend` / `before` / `after` / `replaceWith`, `Element.remove()`
* `NodeList.prototype.forEach`
* `window.console`, `window.performance.now()`, `requestAnimationFrame` / `cancelAnimationFrame`
* `MutationObserver`, `IntersectionObserver`, `ResizeObserver`
* `DOMImplementation.createHTMLDocument()`
* `addEventListener(type, listener)` with two arguments, `getComputedStyle(el)` with one argument
* `Promise` (`then`/`catch`/`finally`, `resolve`/`reject`/`all`/`race`, thenable assimilation),
  `fetch()` (`text()`/`json()`, `status`/`ok`/`statusText`/`headers`, GET/POST bodies) and
  `queueMicrotask()`
* `getAttribute('class')` / `className` return the class attribute as it was set (whitespace
  preserved); `getAttribute('type')` on `<input>` keeps its case, the `type` property stays lower case
* `table.rows` includes `tr` elements that are direct children of the table
* `document.title` works for documents built through the DOM (XHTML/XML documents);
  `doctype.internalSubset` is `null` when there is no internal subset
* `createElement()` / `createElementNS()` raise `INVALID_CHARACTER_ERR` for names that are not
  valid XML Names (`0div`, `-div`, `.div`) and `NAMESPACE_ERR` for malformed qualified names
  (`:div`, `a:`)
* `data:` URLs may contain whitespace in their base64 payload
* `Element.getBoundingClientRect()` and `getClientRects()` (the Gecko 1.9 geometry API that
  jQuery 1.9+ uses for `.offset()`; without it jQuery fell back to `pageYOffset`, so sticky
  headers and virtual lists measured the scroll position instead of the element). The rectangle
  is the border box of the element's primary frame in viewport coordinates, so it follows
  scrolling (including the scroll offsets of `overflow: auto` / `scroll` ancestors); an element
  without a frame (`display: none`) gives an all-zero rectangle. `getClientRects()` reports the
  same single rectangle (an inline element does not get one rect per line box)

* `Symbol` (an object with a unique string value: `typeof` gives `object`), `Map`, `Set`,
  `WeakMap`, `WeakSet`, with iterators that `for…of`, spread and `Array.from` accept
* `new Event()` / `new CustomEvent()` (`instanceof CustomEvent` is false), `URL`,
  `URLSearchParams`, `matchMedia()` (width, height, orientation, resolution and the common
  user-preference queries)
* `toggleAttribute`, `getAttributeNames`, `replaceChildren`, `getRootNode`, `isConnected`

**CSS**

* unprefixed `border-radius` (+ camelCase style accessors), `box-sizing`, `user-select`,
  `appearance`, `background-clip` / `background-origin`, `column-*`
* CSS3 structural pseudo-classes (`:nth-child()`, `:nth-last-child()`, `:nth-of-type()`, …)
* logical properties for left-to-right text (`margin-inline-*`, `padding-block-*`,
  `inline-size`, `max-block-size`, `border-inline-start`, `inset-*` and the two-value
  `margin-inline` / `padding-inline` / `margin-block` / `padding-block`)
* `:is()`, `:where()` and `:not()` with a list of selectors, in style sheets and in the
  Selectors API
* `@layer` (the rules apply; layer priority is not implemented, they cascade in source order),
  `@supports` (property values and `selector()`), `@media` nested in `@media`, and range media
  queries such as `(width >= 768px)` or `(400px <= width < 800px)`
* the `rem` unit
* correct restyle of siblings (and their descendants) when DOM nodes are inserted/removed, and of
  the parent when text data changes
* `:empty` ignores comment nodes and zero-length text nodes
* class names are separated by HTML white space only (space, tab, LF, FF, CR)
* the selector matcher backtracks when a descendant combinator is followed by `~`
* case-sensitive `[id=…]` / `[for=…]` attribute selectors in HTML
* `StyleSheet.href` is `null` for embedded style sheets; changing the text of a `<style>` element
  reparses the sheet
* media queries: `(min-width: …)`, `(max-width: …)`, `min-height`/`max-height`, `min-color`/
  `max-color`, `min-monochrome`/`max-monochrome`, `min-resolution`/`max-resolution`
  (`dpi`/`dpcm`/`dppx`), the boolean forms, `not` / `only`, comma separated query lists, and the
  invalid-query rules (`@media (bogus), all` matches, `@media all and (bogus)` does not).
  Lengths in `px`, `em`, `ex`, `in`, `cm`, `mm`, `pt`, `pc`. They work in `@media` rules,
  `@import` and in the `media` attribute of `<style>` / `<link>`, and are re-evaluated when the
  viewport changes (window resize or an iframe being resized from script). The document is
  restyled only when a query really changes its result: a viewport that differs by a pixel or two
  because a scrollbar came or went no longer restarts the restyle (that loop kept one core busy on
  every page and made scrolling crawl); and the sibling restyle for the structural pseudo-classes
  (`:first-child`, `:nth-child()`, …) is skipped while the frames of existing content are rebuilt,
  so a table cell whose child has an `::after` rule no longer rebuilds it forever
* flexbox containers: `display: flex` has its own layout frame (`nsFlexFrame`) with
  `flex-direction: row | column`, `flex` / `flex-grow` / `flex-shrink` / `flex-basis`,
  `align-items`, `align-self`, `justify-content`, `order`, auto margins, absolutely positioned
  children and `flex-wrap` / `flex-flow` for row containers. Items shrink down to their content
  when the row is too narrow (in columns only empty and scrolling items shrink), `min-width` /
  `max-width` are honoured, and a bare run of text becomes an item of its own.
  `display: inline-flex` and XUL boxes still use the older box emulation. A percentage
  `flex-basis` given in the `flex` shorthand with a positive grow factor sizes columns (an
  approximation). `gap` works between items and between wrapped rows. Wrapping of columns and the
  `*-reverse` directions are not supported. Floated and positioned flex containers keep their
  layout (before, they fell back to a plain block)
* CSS grid: `display: grid` with `grid-template-columns` / `-rows` (lengths, percentages, `fr`,
  `auto`, `min-content`, `max-content`, `minmax()`, `fit-content()`, `repeat()` with `auto-fill`
  and `auto-fit`), `grid-template-areas`, `grid-area`, `grid-column` / `grid-row` with line numbers
  and `span`, `grid-auto-rows`, `grid-auto-flow`, `gap` (also with the `grid-` prefix),
  `justify-items`, `place-items`, `align-items`, `align-self`, `justify-content` and auto margins.
  Not supported: `inline-grid` (laid out as an inline block), the `grid` and `grid-template`
  shorthands, the `grid-column-start` / `-end` and `grid-row-start` / `-end` longhands, named
  lines, `justify-self` and `align-content`. A grid has at most 1024 columns and 1024 rows.
  `element.style` has no properties for the grid features; use `setProperty`
* `display: contents` is not supported. One common case works: a wrapper in a grid whose children
  name areas of that grid is put over those areas (developer.mozilla.org lays out this way)
* `:focus-within`
* translucent `rgba()` / `hsla()` backgrounds, borders and outlines: they were painted solid, so
  even a fully transparent background came out black. A fully transparent colour is now not
  painted; a partly transparent one is mixed with the background colour underneath (white if
  there is none). It still covers text and images behind it, and text colour is always opaque
* `inset`, `word-wrap: break-word` / `overflow-wrap` (a word too wide for its line is cut; the
  minimum width of tables and floats stays that of the whole word) and `:focus-visible`
  (treated like `:focus`, so it also shows after a mouse click). `element.style` has no
  properties for these, `flex-shrink`, `flex-basis` or `align-self`; use `setProperty`
* a rule that sets `mask-image`, `mask-size` or another `mask` property (not supported) does not
  apply its background colour, so icon masks no longer show up as solid squares
* a percentage `max-width` no longer shrinks images, or collapses blocks, while the containing
  block is still being sized to its content (tables, floats, flex items)
* custom properties per element: `--name: value` and `var(--name)` / `var(--name, fallback)`
  follow the cascade and inheritance (themes per subtree, `.btn.primary { --bg: ... }`, media
  queries, `style` attributes, `style.setProperty('--x', ...)`,
  `getComputedStyle(e).getPropertyValue('--x')`). Rules are only re-evaluated for pages that use
  them. Not as in the standard: a value that turns out invalid keeps what an earlier declaration
  of the same rule set; `var()` does not work with the `!important` order between style sheets in
  every case; custom properties are not listed by `style.item()`
* `calc()` for lengths: sums of lengths (`px`, `em`, `ex`, `in`, `cm`, `mm`, `pt`, `pc`, `rem`),
  `*` and `/` by a plain number and parenthesized sub-expressions, e.g.
  `width: calc(100px + 20px)`, `padding: calc(4px + 2px) calc(3px * 2)`,
  `width: calc((10px + 5px) * 2)`. A sum of percentages folds into one percentage
  (`calc(60% + 10%)` is `70%`). Lengths and percentages can be mixed (`calc(100% - 20px)`) in
  `width`, `height`, their `min-` / `max-` forms, `left` / `right` / `top` / `bottom`, margins and
  paddings, and in the width of a table and of columns and first-row cells of a
  `table-layout: fixed` table. Automatic table layout ignores such a column width, and in font
  sizes the declaration is still dropped
* web fonts (`@font-face`): TrueType, OpenType and WOFF, downloaded only when an element uses
  the family. Each file is renamed and registered privately with GDI (on Windows 9x through a
  temporary file that other programs can see). WOFF2, EOT and SVG fonts cannot be read; of a
  family only the regular face is loaded, and GDI fakes bold and italic. Ligature icon fonts
  (Material Icons) show icons on Windows 10; older systems are likely to show the words.
  **The font file is parsed by Windows itself**: on a system that no longer gets security fixes,
  set `gfx.downloadable_fonts.enabled` to `false` in `about:config`
* WebP images (lossy, lossless, transparency), decoded by the bundled libwebp 1.6.0 (BSD
  licence, `modules/libpr0n/decoders/webp/libwebp`). Image requests now send `Accept: image/webp`.
  Animations play like animated GIFs, with full transparency. An image appears once it has been
  downloaded completely; all frames of an animation are decoded at once and kept in memory, and
  an animation of more than 4 million pixels in total shows only its first frame
* github.com: GitHub fills the commit messages and dates of its file lists, and the side column
  (releases, contributors, languages) and release download links from scripts of the page,
  which this engine does not run. A small built-in script, active on github.com only, fills them
  from the same data. It depends on the layout of GitHub's pages and may stop working when that
  changes

* `document.createNodeIterator()` (sanitizers such as DOMPurify need it); it and
  `createTreeWalker()` need only the root argument, and a value thrown by their filter reaches the
  caller unchanged. `getSVGDocument()` on `iframe` and `object`, and `getNumberOfChars()` on SVG
  `text` / `tspan` (counts the text with white space collapsed)

## Test results

* **Acid3 (http://acid3.acidtests.org/): 87 / 100** (64 / 100 before the ES3/ES5 conformance
  work, 70 / 100 before the DOM/CSS conformance work, 80 / 100 before media queries,
  81 / 100 before NodeIterator). The remaining failures are DOM Range, event capture, SVG,
  XML well-formedness and HTML5 tree construction.
* CSS3 Selectors Test (tools.css3.info/selectors-test): **41/41 selectors, 574/574 checks**
* local test pages (es6-test 92, promise-fetch-test 27, media queries 45, acid3fix-test 43,
  flexbox 22, flex-wrap 13,
  flex-basis 8, image max-width 7, window-shims-test 21, custom properties 18 + 8 + 32, calc 14 + 16, rem-test 12, selectors-api,
  dom-api, border-radius, es6-shims 27, css-modern 58, flex-spec 43, es-ops 146, webp 33,
  css-small 53, fontface 9, grid 60, traversal 12): all passing

