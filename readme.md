# RetroZilla 2.3++

Fork of [RetroZilla](https://rn10950.github.io/RetroZillaWeb/) 2.3 (Gecko 1.8.1.24,
SpiderMonkey 1.7) with backported web-platform APIs and JavaScript syntax that today's
websites expect. The target is unchanged: a usable browser for Windows 95 / Windows NT 4.0
class machines.

Everything listed below is implemented inside the engine (`js/src`, `dom`, `content`,
`layout`) - nothing is a page-level polyfill. The fork is 36 commits on top of a RetroZilla 2.3
source import (with the altpc patch); run `git log --oneline` to see them individually.

## Download

Ready-to-run Windows build: **[Releases](https://github.com/Snugis/RetroZilla-2.3-plus/releases/latest)**
(`RetroZilla-2.3-plus-win32.zip` - unpack it and run `retrozilla.exe`, no installer needed;
the profile is created in `%APPDATA%\RetroZilla` on first start).

## JavaScript (SpiderMonkey 1.7, `js/src`)

* native `JSON` object - `JSON.parse` / `JSON.stringify` (including `toJSON`, `replacer`,
  `reviver` and wrapper objects)
* `String.prototype.trim`, `Array.isArray`, `Object.keys`, `Function.prototype.bind`
* `Object.defineProperty` / `defineProperties`, `getOwnPropertyDescriptor`,
  `getOwnPropertyNames`, `Object.create`, `getPrototypeOf`, `assign`, `freeze`, `seal`,
  `preventExtensions`, `isFrozen`, `isSealed`, `isExtensible`
* ES6 standard library: `Array.prototype.includes` / `find` / `findIndex` / `fill`,
  `Array.of` / `Array.from`; `String.prototype.startsWith` / `endsWith` / `includes` /
  `repeat` / `padStart` / `padEnd`; `Number.isNaN` / `isFinite` / `isInteger` / `parseInt` /
  `parseFloat`; `Math.trunc` / `sign` / `log2` / `log10` / `cbrt` / `hypot`;
  `Date.prototype.toISOString` / `toJSON`
* contextual `let` declarations and optional catch binding (`catch { ... }`) for scripts of the
  default language version
* ES6 template literals (multi-line strings with `${}` substitution)
* ES6 arrow functions, including lexical `this`
* ES6 shorthand object literals: property shorthand `{ a, b }` and method shorthand
  `{ f(x) { ... } }`
* ES6 default parameter values for functions and arrow functions

## DOM and Web APIs (`dom`, `content`)

* `document.getElementsByClassName`, `Element.classList`, `document.head`
* Selectors API: `querySelector`, `querySelectorAll`, `matches`, plus `Element.closest()`
* DOM4/HTML5 element APIs: `children`, `firstElementChild`, `lastElementChild`,
  `previousElementSibling`, `nextElementSibling`, `childElementCount`, `element.remove()`,
  `classList.toggle()` / `replace()`
* `Element.dataset` (`DOMStringMap`)
* DOM4 `Node.contains()`
* `NodeList.forEach()` and the ParentNode / ChildNode methods `append()`, `prepend()`,
  `before()`, `after()`, `replaceWith()` - installed on the DOM prototypes of every window by a
  small JS shim
* `DOMImplementation.createHTMLDocument()`
* `addEventListener(type, listener)` with two arguments, plus an options object
  (`{ capture: ... }`) as third argument
* `window.console`, `window.performance` (`performance.now()` is relative to page start and
  uses the same clock as the `requestAnimationFrame` timestamp), `requestAnimationFrame` /
  `cancelAnimationFrame`, `MutationObserver` / `IntersectionObserver` / `ResizeObserver`
* XPConnect: trailing scalar and string arguments may be omitted by JavaScript callers, so
  `getComputedStyle(el)`, `cloneNode()`, `removeEventListener(type, listener)` and friends work
  as in modern browsers
* `Promise` (`then`/`catch`/`finally`, `resolve`/`reject`/`all`/`race`, thenable assimilation),
  `fetch()` (`text()`/`json()`, `status`/`ok`/`statusText`/`headers`, GET/POST bodies,
  plain-object or headers-object `init`) and `queueMicrotask()` - plain JS on top of
  `setTimeout` and `XMLHttpRequest`, installed as globals of every window
* `getAttribute('class')` and `className` return the class attribute the way it was set
  (whitespace preserved), `getAttribute('type')` on `<input>` keeps the case it was written in
  while the `type` property stays lowercase
* `table.rows` also lists `tr` elements that are direct children of the table
* `document.title` works for documents built through the DOM (XHTML/XML documents), and
  `doctype.internalSubset` is `null` when the document type has no internal subset
* `createElement()` / `createElementNS()` raise `INVALID_CHARACTER_ERR` for a name that is not
  a valid XML Name (`0div`, `-div`, `.div`) and `NAMESPACE_ERR` for a malformed qualified name
  (`:div`, `a:`)
* `data:` URLs may contain whitespace in their base64 payload

## CSS (`layout/style`, `layout/base`)

* unprefixed `border-radius` (aliased to `-moz-border-radius*`) and camelCase
  `style.borderRadius*` accessors
* CSS3 structural pseudo-classes: `:nth-child()`, `:nth-last-child()`, `:nth-of-type()`,
  `:nth-last-of-type()`, `:first-of-type`, `:last-of-type`, `:only-of-type`, `:only-child`,
  `:empty`
* unprefixed aliases `box-sizing`, `user-select`, `appearance`, `background-clip`,
  `background-origin`, `column-count`, `column-width`, `column-gap`; CSS3 `-box` keyword
  spellings; the `rem` unit
* style is invalidated for the siblings of a node that is inserted or removed, so
  `:first-child` / `:last-child` / `:nth-*` stay correct on dynamic pages
* `[id=value]` and `[for=value]` are matched case-sensitively in HTML, like in modern browsers
* `:empty` ignores comment nodes and zero-length text nodes, and a text data change restyles the
  parent, so `:empty` / `:-moz-only-whitespace` stay correct on dynamic pages
* the selector matcher backtracks when a descendant combinator is followed by `~`, so
  `#a ~ div div + div` matches as it does in a modern browser
* class names are separated by HTML white space only (space, tab, LF, FF, CR), so `\f`, U+2003
  and U+3000 stay part of a class name
* `StyleSheet.href` is `null` for embedded style sheets and changing the text of a `<style>`
  element reparses the sheet
* media queries: `and`-joined feature expressions (`min-width`, `max-width`, `min-height`,
  `max-height`, `min-color`, `max-color`, `min-monochrome`, `max-monochrome`, `min-resolution`,
  `max-resolution`, `min-device-width` / `min-device-height` and their `max-` and boolean forms),
  `not` and `only`, comma separated query lists, and the invalid-query rules (`@media (bogus), all`
  matches, `@media all and (bogus)` does not). Lengths are accepted in `px`, `em`, `ex`, `in`,
  `cm`, `mm`, `pt`, `pc`, resolutions in `dpi`, `dpcm` and `dppx`. They work in `@media` rules,
  `@import` and in the `media` attribute of `<style>` / `<link>`, and are re-evaluated when the
  viewport changes (window resize, an iframe being resized from script)

## Test results

* Acid3 (<http://acid3.acidtests.org/>): **81 / 100** (70 / 100 before the DOM/CSS conformance
  fixes; the remaining failures are DOM Range, DOM Traversal (`createNodeIterator`), event
  capture, SVG, XML well-formedness and HTML5 tree construction)
* CSS3 Selectors Test (<https://tools.css3.info/selectors-test/test.html>):
  **41 of 41 selectors passed, 0 buggy, 0 unsupported - 574 of 574 checks**
* local test pages used during development (not part of the source tree): ES6 syntax and
  standard library (92 checks), `Promise`/`fetch` (27), media queries (45), Acid3 conformance
  fixes (41), Selectors API, DOM API, `rem`, `border-radius`, window shims (21), plus xpcshell
  suites for the JavaScript engine

## Building

Exactly as upstream - see the RetroZilla instructions below (Visual Studio 6 + MozillaBuild).
Nothing in this fork changes the build system.

## License

Same as upstream: MPL 1.1 / GPL 2.0 / LGPL 2.1, see `LICENSE`.

