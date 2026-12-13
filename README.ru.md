# Prismflow

**Небольшой читаемый скриптовый язык вокруг потоков — без `if`, `while` и `for`.**

[Песочница](https://polka-we.github.io/prismflow-lang/) · [Учебник](docs/tutorial.ru.md) · [English](README.md)

```
users = [[name: "Аня", age: 20], [name: "Боря", age: 15], [name: "Вера", age: 31]]
users where .age > 17 select .name :: print      // Аня, Вера
```

**[Онлайн-песочница](https://polka-we.github.io/prismflow-lang/)** работает целиком в браузере (один файл
`docs/index.html`), с готовыми примерами на русском и английском.

## В чём уникальность

- **Нет операторов управления.** Ветвление — выражение `is`, повторение — `::` («для каждого элемента потока»).
  Есть `next`, `stop` и ранний `return`, поэтому BFS, Дейкстра и решето пишутся коротко.
- **Потоки везде:** `range(1, 10).map(f).filter(g)::print`, в том числе бесконечные.
- **Слова вместо скобок:** `where`, `select`, дырки `_`, UFCS (`x.f(a)` = `f(x, a)`); метод можно передать как функцию: `.map(split)`.
- **Точные числа:** длинные целые и точные десятичные `0.1d + 0.2d == 0.3d`.
- **Ошибки — значения:** `10 / 0 ?? "запасное"`.
- `=` — константа, `:=` — переменная; динамическая типизация, блоки по отступам, объекты `[k: v]`.
- **Два движка, одно поведение:** ядро на C99 (встраиваемое, работает на Android/Termux) и JavaScript (песочница), сверяются 700+ общими тестами.
- Подсказки «возможно, вы имели в виду …».

## Установка

Одной командой (Termux, Linux, macOS; в Termux и на macOS сборка идёт из исходников, нужен компилятор C: `pkg install clang make`):

```sh
curl -fsSL https://polka-we.github.io/prismflow-lang/install.sh | sh
prismflow program.pr
```

Ставятся `prismflow` (интерпретатор) и `prismcheck` (статический проверяющий). Для Linux x86_64 и aarch64 скачивается готовый бинарник
из последнего релиза, в остальных случаях сборка идёт локально. Удалить: стереть оба файла из каталога установки (скрипт его
напечатает). Вручную: `make -C c install PREFIX=~/.local`.

## В веб-страницах

Prismflow работает как язык скриптов HTML-страницы, вместо JavaScript:

```html
<button id="b">Нажми</button>
<p id="out"></p>
<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
n := 0
query("#b").on_click::
    n += 1
    query("#out").text := `нажато {n}`
</script>
```

Руководство (DOM, события, canvas, таймеры, хранилище и список привычек из JavaScript, которые не работают): [docs/web-guide.ru.md](docs/web-guide.ru.md) ([English](docs/web-guide.md)). Для нейросетей есть один текстовый файл: [llms.txt](https://polka-we.github.io/prismflow-lang/llms.txt). Примеры: [`examples/web/`](examples/web).

## Веб-сервер

Prism умеет и принимать запросы (C-движок): HTTP-маршруты, статические файлы, куки, WebSocket.

```
http.serve(8080, [
    ["GET /", req -> "Привет от Prism"],
    ["GET /users/:id", req -> http.json([id: req.params.id])]
])
```

Запуск: `prismflow --serve server.pr`. См. раздел учебника «Веб-сервер» и [`examples/server/`](examples/server). Встроенного HTTPS нет: для публичного сайта поставьте перед ним Caddy или nginx.

## Запуск из исходников

```sh
cd c && make
./prism ../examples/fizzbuzz.pr
bash tests/run.sh
```

Нужен только компилятор C99 и pthreads. JS-версия: `sh web/mk_engine.sh`, затем `node web/run.js файл.pr`.

Встраивание в C — см. [README.md](README.md#embedding-in-c) и `c/include/prism.h`. Доступ к файлам и HTTP по умолчанию выключен ([SECURITY.md](SECURITY.md)).

## Скорость

Интерпретатор без JIT: примерно между Lua без JIT и CPython. Выбор алгоритма важнее микро-оптимизаций (решето в учебнике).

## Нативные модули (C, C++, Rust)

Библиотеки на C, C++ или Rust подключаются через `from("name")` по небольшому стабильному C ABI (`c/include/prism_ext.h`):

```sh
prismflow --native libs program.pr    # from("mylib") загрузит libs/mylib.so; выключено по умолчанию, не изолировано
```

Только C-движок. Примеры на всех трёх языках (с крейтом для Rust) — в `c/examples/native/`; см. раздел учебника «Нативные модули».

## Песочница, отладка, профилирование

```
prismflow --sandbox --time 2 untrusted.pr    # без файлов/сети/сервера, лимиты времени, вывода и памяти
prismflow --trace program.pr                  # каждый вызов и возврат в stderr (--trace-only f,g)
prismflow --profile program.pr                # вызовы и время по функциям
prismflow --doc program.pr                    # Markdown из комментариев ///
```
Подробнее — раздел руководства «Безопасный запуск, отладка, форматы данных».

### Короткие формы
`req` = `request`, `sel`/`wh` = `select`/`where`, `.rev()`/`.cnt()`, `request.word()`/`request.int()`, `crange(n)` = `range(1, n + 1)`, `f n < 0 = ...`; целые float и `bool` работают как индексы (`list[4 / 2]`). Длинные имена работают как раньше. См. раздел «Короткие формы» в руководстве.

## Структура

`c/` — ядро и тесты, `web/` — JS-движок и исходники песочницы, `docs/` — собранная песочница и учебники, `examples/` — примеры.

Статус: 0.10, синтаксис может измениться до 1.0. Лицензия: [MIT](LICENSE).
