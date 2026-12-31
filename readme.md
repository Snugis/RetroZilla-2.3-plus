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

---

# RetroZilla

RetroZilla is a fork of Gecko 1.8.1 for improved compatibility on the modern web, with Windows 95 and Windows NT 4.0 in mind. Right now, RetroZilla's rendering capabilities are pretty similar to Firefox 2.0's, but as RetroZilla progresses, so will its capabilities.

RetroZilla Suite is the primary target of RetroZilla, but code exists in the tree to build RetroZilla Browser (Firefox 2) and xulrunner.

### Supported Operating Systems
* Windows 95
* Windows 98
* Windows Me
* Windows NT 3.51
* Windows NT 4.0

This webpage is geared more towards building RetroZilla from source. To install RetroZilla, or to learn more about using it, [go to the RetroZilla website](https://rn10950.github.io/RetroZillaWeb/)

## Building

I currently do my release builds on Windows 2000 SP4 with Visual Studio 6.0 and MozillaBuild 1.2. This method works on Windows XP/2003 x86 as well.

1. You're going to need to install VC6, [MozillaBuild 1.2](https://ftp.mozilla.org/pub/mozilla/libraries/win32/MozillaBuildSetup-1.2.exe), [VC6 SP5](https://github.com/rn10950/RetroZillaWeb/releases/download/0/vs6sp5.exe) (not SP6) and [VC6 Processor Pack](https://github.com/rn10950/RetroZillaWeb/releases/download/0/vcpp5.exe).

2. Place your source somewhere in a directory without spaces if it's not already. I recommend something like C:\projects\RetroZilla\RetroZilla. 

3. Start `start-msvc6.bat` in C:\mozilla-build\. This will open a UNIX-type shell window. navigate to your source directory. It uses UNIX-style file paths with the Windows drive letters as the first child directory (e.g. C:\WINDOWS\System32 will be /c/WINDOWS/System32 in MSYS shell) 

4. Copy mozconfig-suite.txt to mozconfig (no extension). Open up your newly created mozconfig in a text editor. You're going to want to change the object directory, I recommend changing it to the parent directory of the source. Using my example for a source directory above, change
`mk_add_options MOZ_OBJDIR=@TOPSRCDIR@/obj-sm95-release`
to 
`mk_add_options MOZ_OBJDIR=/c/projects/RetroZilla/obj-rzSuite-release`

4. Now just run `make -f client.mk configure build` from the MSYS shell and wait. On a VM running on a modern host, building should take 20-40 minutes. On XP-era desktops expect building to take about 1 hour and 20 minutes to 2 hours.

If start-msvc6.bat can't find your VC6 installation, add the following line to start-msvc6.bat, after "SET MOZILLABUILD=..."

`SET VC6DIR=C:\Program Files\Microsoft Visual Studio\VC98`

### 64-bit Build OSes
It is possible to build on Windows XP/2003 x64. The instructions from above are mostly the same, however you need to install [MozillaBuild 1.5](https://ftp.mozilla.org/pub/mozilla/libraries/win32/MozillaBuildSetup-1.5.exe) instead. 

**Important:** start-msvc6.bat must be run from a 32-bit command prompt. The MSYS shell will run inside a win32 console window instead of rxvt. To start a 32-bit command prompt, you can paste the following into the run dialog: `C:\WINDOWS\SysWOW64\cmd.exe`

I do not know if building works on Windows Vista/7/8.x/10/11. I suspect your biggest roadblock would be VC6.

## Incremental Builds
If you have already built RetroZilla and you would like to save time by building only a small subset of the program to test a change you made, run make from the corresponding folder in your object directory. Depending on what you changed, building should only take a few minutes.

EX: If you made a change to `retrozilla/xpfe/browser/resources/content/navigator.xul`, cd into `{OBJDIR}/xpfe/browser/resources/content` using MSYS shell and run `make`.

## Other Platforms (Mac/Linux/etc)
I do not have the time or resources to port to other platforms myself at this time, however I am more than willing to add patches to support other platforms as long as they don't break the main win32 version. All platform code from the Mozilla tree at 1.8.1 has been left in. Any ported binaries will be linked here as long as they are built without any uncommitted changes.

## Building an Installer
From the xpinstall folder in your object directory, run `make installer`.

## Contributing to RetroZilla
To learn more about contributing to RetroZilla, please read the [contributing page](contributing.md).

## Donating to RetroZilla
While RetroZilla will always remain free, countless hours went into working on it. If you would like to give a tip to show your appreciation, you may do so at my [PayPal doation page](https://www.paypal.com/donate/?hosted_button_id=RAMWYD65G5X5J).
