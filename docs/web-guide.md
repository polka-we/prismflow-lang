# Prismflow in HTML pages: a guide

Prismflow runs in the browser as a script language for pages, in place of JavaScript. One file, no build step.

```html
<!doctype html>
<meta charset="utf-8">
<button id="b">Click</button>
<p id="out"></p>

<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
n := 0
query("#b").on_click::
    n += 1
    query("#out").text := `clicked {n}`
</script>
```

Every `<script type="text/prism">` is run in order when the page loads. `src="app.pr"` also works (on a server: GitHub Pages, any hosting). Opening the page by double click (`file://`) cannot load `src="app.pr"` (a browser rule), so write the code inside the page, or pack everything into one file with `python3 web/prism-pack.py page.html`.

Errors show in the browser console and in a red box at the bottom of the page, with the line number inside the script block.

## 1. The language in one screen

Prismflow is **not** JavaScript. Models and people used to JS most often make these mistakes:

| JavaScript habit | Prismflow |
| --- | --- |
| `let x = 1` / `const x = 1` | `x = 1` (constant) or `x := 1` (can change later) |
| `x = x + 1` for a `:=` variable | `x := x + 1` or `x += 1`; a plain `=` never changes an existing name |
| `if (c) {a} else {b}` | `is c -> a else -> b` (one line) or a block: `is c ->` + indented lines |
| `for (const x of xs) {…}` / `while` | `xs:: x ->` + indented body; `range(10):: i ->`; there is no `while` |
| `function f(a, b) { return a + b }` | `f(a, b) = a + b` or `f a b = a + b`; a block body is indented and its last expression is the result |
| `(x) => x * 2` | `x -> x * 2` or `_ * 2` |
| `{ a: 1, b: 2 }` / `[1, 2]` | `[a: 1, b: 2]` / `[1, 2]`; empty: `[:]` / `[]` |
| `"text " + x`, `` `text ${x}` `` | `` `text {x}` `` (backticks, `{expr}`) |
| `null`, `undefined` | `none` |
| `&&`, `||`, `!` | `and`, `or`, `not` |
| `xs.length`, `xs.push(x)` | `xs.len()` or `len(xs)`; for `xs := []`: `xs += x` |
| `Object.keys(o)` | `o.keys()`; also `o.values()`, `o.has("k")` |
| `//` comments, `;` | `//` comments; no semicolons (`;` is just a line break) |
| `{ }` blocks | indentation (4 spaces) after a line that ends with `=`, `->`, `::` or `match` |
| `try / catch` | errors are values: `f.catch_error(e -> …)`, `x match is error -> …` |

Operators: `+ - * / % **`, `== != < <= > >=` (chains like `0 <= n < 10` work), `a ?? b`, `a?.b`, `x in xs`.

A few things to know:
- `/` on integers gives a float; use `div(a, b)` for an integer quotient.
- An `is` line without `else` is a statement. If you need the value, you must write `else`.
- `xs::x -> …` is a loop over an array, a string's `.chars()`, a `range`, or an object's `.items()`. `next` skips an item, `stop` ends the loop.
- A name made with `:=` can be changed from inside a function that sees it. A name made with `=` cannot.
- Methods are functions: `x.f(a)` is `f(x, a)`, and your own functions work as methods.

Frequently needed:

```
xs = [3, 1, 2]
print(xs.sort(), xs.map(_ * 2), xs.filter(_ > 1), xs.sum(), xs.len())
o = [name: "Ann", age: 30]
print(o.keys(), o.values(), o.name, o["age"])
o.items():: [k, v] -> print(k, v)
"a,b,c".split(",").join("-")
print("hello".upper(), "  x ".trim(), "abc".contains("b"))
```

(Everything else: the full [tutorial](tutorial.md).)

## 2. The page: finding and changing elements

| Prismflow | What it does |
| --- | --- |
| `query("#id")` | the first element matching a CSS selector, or `none` |
| `query_all(".item")` | an array of all matches |
| `create("li", "text")` | a new element (not yet on the page) |
| `el.query(sel)`, `el.query_all(sel)` | search inside an element |
| `parent.append(el)`, `el.remove()`, `el.clear()` | add, delete, empty |
| `el.text := "…"` / `el.html := "<b>…</b>"` | text / HTML content |
| `el.value`, `el.checked` | a form field's value / checkbox state; assign with `:=` |
| `el.class := "a b"`, `el.add_class("x")`, `el.remove_class("x")`, `el.toggle_class("x")`, `el.has_class("x")` | CSS classes |
| `el.style.color := "red"`, `el.style.font_size := "20px"` | inline style (`font_size` is `fontSize`) |
| `el.attr("href")`, `el.attr("href", "/x")` | read / set an attribute |
| `el.data.id` | the `data-id` attribute |
| `el.hide()`, `el.show()`, `el.focus()` | |
| `el.parent`, `el.children` | navigation |
| `page.title`, `page.url`, `page.body` | the document |
| `prompt("Name?")`, `confirm("Sure?")`, `alert("Hi")` | browser dialogs (`prompt` gives text or `none`) |

Every other JavaScript property or method of the element is available too, and `snake_case` names turn into JavaScript `camelCase`: `el.get_bounding_client_rect()` is `getBoundingClientRect()`, `el.text_content` is `textContent`.

Assign fields with `:=` (on page elements `=` is accepted too): `el.text := "hi"`.

## 3. Events are streams

```
button.on_click:: e ->
    print("clicked", e.x, e.y)
```

`on_click::` **subscribes** and returns at once; the body runs for every click. Any browser event works: `on_input`, `on_change`, `on_submit`, `on_keydown`, `on_keyup`, `on_mousemove`, `on_touchstart`, `on_focus`, … (`on_<event name>`).

Handlers receive `e` with `e.type`, `e.target`, `e.value` (the target's value, if any), `e.key`, `e.x`, `e.y`, and `e.prevent()` (like `preventDefault`). `on_submit` calls `preventDefault` for you.

If you need the old style: `el.onclick := handler` also works (one handler at a time, and `e` is the raw browser event).

**Important:** `<button onclick="add()">` in HTML calls a *JavaScript* function `add`, and Prismflow functions are not visible there (`add is not defined`). Subscribe from Prismflow instead: `query("#b").on_click:: add`. If you must keep the attribute, publish the function: `js.add := add`.

## 4. Timers and waiting

```
every(1000):: _ -> print("every second")      // a stream of ticks
after(3000):: _ -> print("once, after 3 s")

countdown() =
    range(5):: i ->
        time.wait(1000)                         // does not block the page
        print(5 - i)
countdown()
```

A function that waits with `time.wait` runs as a background task; the page stays responsive.

## 5. Browser storage, network, window

```
storage.set("name", "Ann")           // localStorage (text only)
print(storage.get("name"))           // none if missing
storage.remove("name")

js.fetch("https://example.com/data.json")
  .then(r -> r.json())
  .then(d -> query("#out").text := d.title)

js.console.log("to the browser console")
js.location.href           // any window property: js.<anything>
```

`js` is the browser's `window`. JavaScript promises work through `.then(f)`. (Telegram Mini Apps: `js.Telegram.WebApp.ready()`, `js.Telegram.WebApp.expand()` and so on.)

## 6. Canvas

```html
<canvas id="c" width="320" height="200"></canvas>
<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
ctx = query("#c").get_context("2d")
x := 0
every(16):: _ ->
    x += 2
    ctx.fill_style := "#111"
    ctx.fill_rect(0, 0, 320, 200)
    ctx.fill_style := "orange"
    ctx.begin_path()
    ctx.arc(x % 320, 100, 10, 0, 6.2832)
    ctx.fill()
</script>
```

The whole 2D API is there: `fill_rect`, `stroke_rect`, `clear_rect`, `arc`, `move_to`, `line_to`, `stroke`, `fill_text`, `draw_image`, `save`, `restore`, `translate`, `rotate`, … Properties are set with `:=` (`ctx.line_width := 3`).

## 7. A complete example: a to-do list

```html
<!doctype html>
<meta charset="utf-8">
<style>li.done { text-decoration: line-through; opacity: .5 }</style>
<form id="f"><input id="t" placeholder="What to do?"> <button>Add</button></form>
<ul id="list"></ul>
<p id="info"></p>

<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
list = query("#list")
info = query("#info")
total := 0

refresh() =
    left = query_all("li").filter(x -> not x.has_class("done")).len()
    info.text := `left: {left} of {total}`

query("#f").on_submit:: e ->
    box = query("#t")
    is box.value.trim() != "" ->
        li = create("li", box.value.trim())
        li.on_click:: _ ->
            li.toggle_class("done")
            refresh()
        list.append(li)
        total += 1
        box.value := ""
        refresh()
refresh()
</script>
```

## Calling Prismflow from JavaScript: `prism.*`

The reverse of `js.*`: in ordinary JavaScript on the same page, `prism` (also `prismflow`) gives access to what the Prismflow scripts declared:

```html
<script type="text/prism">
f = _ + 1
counter := 0
</script>
<script>
  prism.onready(() => {            // Prismflow starts after the page is parsed
    console.log(prism.f(2))        // 3
    prism.counter = 40             // variables declared with := can be assigned
    console.log(prism.counter)     // 40
    prism.run('print(f(10))')      // run more Prismflow code in the same scope
  })
</script>
```

Rules: numbers and strings are converted both ways (a whole JS number becomes an `int`); arrays and objects are copied (changing the copy does not change the Prismflow value, assign it back instead); functions are called as `prism.f(args)`; `prism.x = v` for a name declared with `=` is an error, and for an unknown name it creates a new mutable variable. A runtime error inside a called function is thrown to the JavaScript caller. `Object.keys(prism)` lists the page's names. A name you declare yourself wins over `onready` / `run`. Inside the playground this is not available (the program runs in a separate worker); it works on pages that load `prism.js`.

## 8. Common mistakes

| Symptom | Reason |
| --- | --- |
| `undefined variable "x"` | the name is not defined before use (the order of lines matters), or it was defined inside another block |
| `"y" is a constant (declared with =)` | a name made with `=` cannot change; declare it with `:=` |
| `add is not defined` in the console | an HTML `onclick="add()"` attribute; see section 3 |
| nothing happens on click | the selector found `none` (a typo in the id), or the script runs before the element exists: put the script **after** the HTML it uses |
| `is condition must be bool, got int` | `is x ->` needs a true/false value: write `is x != 0 ->` |
| `x.length` / `x.push` fail | use `x.len()` and `x += item` |

Where to read further: the [tutorial](tutorial.md) (all language features), the [playground](https://polka-we.github.io/prismflow-lang/), and `examples/web/` in the repository (`todo.html`, `canvas.html`).

## Several script blocks, an external `.pr` file, helpers

All `<script type="text/prism">` blocks of a page share one scope, so a later block can use functions from an earlier one. A block may load code with `src`:

```html
<script src="prism.js"></script>
<script type="text/prism" src="draw.pr"></script>
<script type="text/prism">
ctx = query("#c").get_context("2d")
ctx.wipe(320, 200, "#123")
ctx.disc(100, 80, 12, "gold")
</script>
```

`src=` needs http/https (GitHub Pages is fine); opened from `file://` the browser forbids it, so inline the code there. Your own functions can be called with dot syntax on page objects (`ctx.box(x, y, w, h, "red")` calls `box(ctx, x, y, w, h, "red")`). `examples/web/draw.pr` has `wipe`, `box`, `disc`, `line`, `label`; `tetris.html` is a complete game that also uses `score.changes::` to keep the label up to date.
