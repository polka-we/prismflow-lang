const BT = '`';
const EX_RU = [
  {
    id: 'basics', name: 'Основы и схемы',
    files: { main: String.raw`// переменные: = константа, := изменяемая
x = 0
y = "Hello"
putln(x + y) // 0Hello

// объект - именованный массив: [ключ: значение]
p = [age: 18, name: "Kirill"]

// схема: массивы -> объекты
a = [
    [18, "Kirill"]
    [19, "Alena"]
] as [age, name]

b = [
    [1.99, "Yogurt"]
    [0.99, "Bread"]
]
b2 = b as [price, name]

putln(p.age)        // 18
putln(a[0].age)     // 18
putln(b2[1].name)   // Bread
putln(a)

// _ - параметр безымянной функции
adults = a.keep(_.age > 18)
putln(adults)
putln(a.find(_.name == "Kirill"))
putln(a.any(_.age > 18))
` }
  },
  {
    id: 'stopnext', name: 'stop и next',
    files: { main: String.raw`// stop завершает цикл, next переходит к следующему элементу
range(100)::i
    is i % 2 == 0 -> next
    is i > 9 -> stop
    putln(i)

// то же внутри стадии потока: next отбрасывает элемент, stop обрывает поток
squares = range(1, 100).map(n ->
    is n % 3 == 0 -> next
    is n > 10 -> stop
    n * n)
putln(squares.list())
` }
  },
  {
    id: 'bfs', name: 'Поиск в ширину (очередь)',
    files: { main: String.raw`// g[v] - список соседей вершины v
g = [[1, 2], [3], [3, 4], [5], [5], []]
dist := [-1] * 6
dist[0] := 0
queue := [0]

// очередь растёт прямо во время обхода: :: берёт и новые элементы
queue:: v
    g[v].keep(dist[_] < 0) :: u
        dist[u] := dist[v] + 1
        queue += u
putln(dist)
` }
  },
  {
    id: 'early', name: 'Ранний return из ветки is',
    files: { main: String.raw`// return внутри ветки is выходит из всей функции, даже из вложенных ::
find_pair target =
    range(1, 10):: a
        range(a, 10):: b
            is a * b == target -> return [a, b]
    return none

putln(find_pair(6))     // первая пара с произведением 6
putln(find_pair(97))    // none: такой пары нет
` }
  },
  {
    id: 'swap', name: 'Обмен a, b := b, a и ссылки на методы',
    files: { main: String.raw`// множественное присваивание: правая часть вычисляется целиком
a := 1
b := 2
a, b := b, a
putln(a, b)

// Фибоначчи без временной переменной
x := 0
y := 1
range(10)::
    putln(x)
    x, y := y, x + y

// имя метода без вызова - ссылка на функцию
putln(["a b", "c d e"].map(split))
putln(["  hi ", " yo"].map(trim))
` }
  },
  {
    id: 'objects', name: 'Массивы и объекты [ ]',
    files: { main: String.raw`// массив: [1, 2, 3]; объект: [ключ: значение]; пустые: [] и [:]
nums = [1, 2, 3]
user = [name: "Аня", age: 20, tags: ["a", "b"]]
empty = [:]
putln(nums, user, empty, [])
putln(user.name, user.tags[1], nums[0])

// изменяемые - только через :=
u := [name: "Боря"]
u.age := 30          // поле добавляется на лету
u.name := "Борис"
putln(u)

// распаковка: [имя:, имя:] для объекта, [a, b, ...rest] для массива
[age:, name:] = user
putln(name, age)
[first, ...rest] = nums
putln(first, rest)
[age: years] = user       // переименовать при распаковке
putln(years)

// раскрытие
putln([...nums, 4], [...user, age: 21])

// проверка структуры
putln(user has "age", nums has 2)
` }
  },
  {
    id: 'words', name: 'where и select',
    files: { main: String.raw`users = [
    [name: "Аня", age: 20]
    [name: "Боря", age: 15]
    [name: "Вера", age: 31]
]

// where - фильтр, select - преобразование; ведущая .имя = _.имя
users.keep(.age > 17).map(.name) :: putln

adults = users.keep(_.age > 17)
putln(#adults)

// цепочку можно переносить
names = users
    .keep(.age > 17)
    .map(.name.upper())
putln(names)

// то же методами
putln(users.keep(_.age > 17).map(_.name))
` }
  },
  {
    id: 'funcs', name: 'Функции: заголовки и _',
    files: { main: String.raw`// заголовок: имя параметры = выражение
square n = n ** 2
add a b = a + b
putln(square(7), add(1, 2))

// блок: после "=" пустая строка-конец, тело с отступом
greet name =
    text = "Привет, {name}!"
    putln(text.interpret())
greet("Kirill")

// безымянные функции: _ , _1, _2
inc = _ + 1
sum = _1 + _2
putln(inc(4), sum(2, 3))
putln(range(1, 6).fold(0, _1 + _2))

// _ в обычном вызове: целое выражение - функция, голый _ - частичный вызов
twice(f, x) = f(f(x))
putln(twice(_ * 2, 5))        // 20
add10 = add(10, _)
putln(add10(5))               // 15

// функция - значение: имя можно передать
putln(range(1, 5).fold(0, add))

// функция по случаям: шаблоны сверху вниз
fact 0 = 1
fact n = n * fact(n - 1)
putln(fact(10))

describe([age: 18]) = "ровно восемнадцать"
describe([first, ...rest]) = "массив, первый " + first
describe(v) = "что-то другое"
putln(describe([age: 18, x: 1]), describe([7, 8]), describe(5))

// оценка: is-цепочка как тело
grade s = is s >= 90 -> "A"
          is s >= 80 -> "B"
          else -> "C"
putln(grade(95), grade(85), grade(10))
` }
  },
  {
    id: 'ranges', name: 'range, in и срезы',
    files: { main: String.raw`// range(конец), range(начало, конец), range(начало, конец, шаг); конец не включается
range(5)::putln                  // 0 1 2 3 4
range(1, 10, 3)::putln           // 1 4 7
range(10, 0, -1)::putln          // 10 ... 1
range(0, 100, 2)::putln          // чётные до 98

// диапазон - поток: массив не создаётся
putln(range(1, 6).map(_ * _).list())

// in работает с диапазоном, строкой, массивом, объектом
putln(range(1, 10) has 5, range(1, 10) has 10, range(0, 10, 2) has 4)
putln("banana" has "an", [1, 2, 3] has 2, [age: 18] has "age")

// цепочка сравнений
x = 7
putln(0 <= x < 10, 0 <= x < 5)

// срезы [от..до]: конец не включается, минус считает с конца
s = "привет"
putln(s[1..4], s[..3], s[-3..])
putln([1, 2, 3, 4, 5, 6][1..3])

// два имени после :: - индекс и значение (ключ и значение у объекта)
["a", "b"]::i,x -> putln(i, x)
[name: "Kirill", age: 18]::k,v -> putln(k, v)
` }
  },
  {
    id: 'isexpr', name: 'is, when и f:(...)',
    files: { main: String.raw`// is-выражение: условие без if
n = 5
size = is n > 100 -> "много" else -> "мало"
putln(size)

// цепочка: строки is подряд работают как else if
score = 85
grade = is score >= 90 -> "A"
        is score >= 80 -> "B"
        else -> "C"
putln(grade)

// ветка может быть блоком: тело с отступом
is n > 3 ->
    putln("n больше трёх")
    putln("и это блок")

// в позиции оператора else можно опустить
is n > 3 -> putln("n больше трёх")

// f:(...) связывает аргументы и откладывает вызов
job = putln:("отложено")
putln("до вызова")
job()

// when: колбэк без аргументов вызывается, если условие истинно
a = [10, 20]
i = 5
putln:(a[i].name) when i < 2      // не выполнится: a[i] не вычисляется
putln:("i >= 2") when i >= 2
(() -> putln("лямбда")) when true

// безопасный доступ: none вместо ошибки
user = none
putln(user?.name ?? "аноним")
` }
  },
  {
    id: 'types', name: 'Типы и методы',
    files: { main: String.raw`// тип: имя и поля (можно значения по умолчанию)
type Point [x, y]
type User [name, age = 18]

p = Point(1, 2)
putln(p, type(p), p is Point)
putln(User("Kirill"), User("Alena", 19))

// метод - обычная функция; тип первого параметра выбирает случай
type Circle [r]
type Rect [w, h]
area(Circle c) = 3 * c.r ** 2
area(Rect [w:, h:]) = w * h
putln(area(Circle(2)), area(Rect(3, 4)))
putln([Circle(1), Rect(2, 5)].map(area))

// вызов через точку: p.f(a) - то же, что f(p, a)
dist(Point a, Point b) = (a.x - b.x) ** 2 + (a.y - b.y) ** 2
putln(p.dist(Point(4, 6)))

// методы для встроенных типов
double n = n * 2
shout s = s.upper() + "!"
putln(5.double(), "привет".shout())

// match по типу
describe v = v match
    is Point -> "точка"
    is Circle -> "круг"
    is int -> "целое"
    else -> "что-то"
putln(describe(p), describe(Circle(1)), describe(3), describe("s"))

// менять на месте можно только объект из := ; константу функция менять не может
move(Point p, dx, dy) =
    p.x += dx
    p.y += dy
q := Point(0, 0)
q.move(2, 3)
putln(q)
// p.move(1, 1)   // ошибка: p - константа (объявлена через =)

// новая копия вместо изменения
c := p.copy()
c.x := 100
putln(p, c)
` }
  },
  {
    id: 'match', name: 'match вместо if',
    files: { main: String.raw`l = 4
// без значения слева: проверяемое значение подставляется само
l match
    is % 2 == 0 -> putln("Yes")
    else -> putln("No")

// условие можно писать полностью
l match
    is l % 2 == 0 -> putln("Yes")
    else -> putln("No")

// несколько условий, ветка-блок
x = 2
x match
    is x > 2 -> putln("3")
    is x > 1 ->
        putln("2")
    else -> putln("0")

// match возвращает значение
is_even n = n match
    is % 2 == 0 -> true
    else -> false
putln(range(10).keep(is_even).list())

// проверка по типу и по структуре
describe v = v match
    is none -> "пусто"
    is error -> "ошибка: " + v.message
    is [age: 18] -> "ровно восемнадцать"
    is [first, ...rest] -> "массив, первый " + first + ", ещё " + #rest
    is int -> "целое число"
    is float -> "дробное число"
    else -> "что-то другое"
putln(describe(none))
putln(describe(10 / 0))
putln(describe([age: 18, name: "Kirill"]))
putln(describe([7, 8, 9]))
putln(describe(42), describe(4.5))
putln(describe("текст"))
` }
  },
  {
    id: 'streams', name: 'Потоки: range, from, take',
    files: { main: String.raw`// :: выполняет действие для каждого элемента
range(5)::x -> putln(x ** 2)

// диапазон - поток: массив не создаётся
putln(range(10).keep(_ % 2 == 0).map(_ * _).list())

// функция превращается в бесконечный поток через .from(старт)
double i = i * 2
double.from(1).take(8)::putln

// пока не выполнится условие
double.from(1).take_while(_ < 100)::putln

// функция с побочным эффектом: поток сам вызывает её
l i =
    putln(i)
    return i + 1
l.from(1).take_while(_ < 10)

// reduce: свернуть поток в одно значение
putln(range(1, 11).fold(0, _1 + _2))

// enumerate, zip, sort, chunk, window
["a", "b", "c"]::i,s -> putln(i, s)
putln([3, 1, 2].sort(), [3, 1, 2].sort(-_))
putln(range(3).zip(["x", "y", "z"]))
putln(range(7).chunks(3).list(), range(4).windows(2).list())
putln([1, 2, 3, 4].avg(), [1, 1, 2, 2].uniq())
` }
  },
  {
    id: 'factorial', name: 'Факториал и Фибоначчи',
    files: { main: String.raw`// 1. по случаям
fact 0 = 1
fact n = n * fact(n - 1)
putln(fact(5))

// 2. без состояния: reduce
fact2 n = range(1, n + 1).fold(1, _1 * _2)
putln(fact2(10))

// 3. через изменяемое состояние
fact3 num =
    result := 1
    range(1, num + 1)::k -> result *= k
    return result
putln(fact3(5))

// Фибоначчи через := и ::
x := 0
y := 1
range(10)::
    putln(x)
    nx = x + y
    x := y
    y := nx

putln("--- поток ---")
// Фибоначчи как поток пар
step([a, b]) = [b, a + b]
step.from([0, 1]).take(10).map(_[0])::putln
` }
  },
  {
    id: 'fizz', name: 'FizzBuzz и простые числа',
    files: { main: String.raw`fizz_buzz n = is n % 15 == 0 -> "FizzBuzz"
               is n % 3 == 0 -> "Fizz"
               is n % 5 == 0 -> "Buzz"
               else -> n
range(1, 21).map(fizz_buzz)::putln

limit = 5000

// простая версия: перебор делителей для каждого числа
is_prime_slow n = is n < 2 -> false
                  else -> not range(2, n).any(n % _ == 0)
putln(range(100).keep(is_prime_slow).list())

// быстрее: один раз строим решето Эратосфена, дальше только проверяем
sieve := [true] * (limit + 1)
sieve[0] := false
sieve[1] := false
range(2, limit + 1):: i
    is sieve[i] and i * i <= limit ->
        range(i * i, limit + 1, i):: j
            sieve[j] := false
primes = range(limit + 1).keep(i -> sieve[i]).list()
is_prime n = primes has n
putln(#primes, primes.take(10).list())

// ещё быстрее: спрашиваем решето напрямую (одно обращение к массиву)
is_prime_fast n = sieve[n]
putln(range(100).keep(is_prime_fast).list() == range(100).keep(is_prime_slow).list())

// time.test(f, повторы) = среднее время одного запуска в мс
putln(round(time.test(() -> range(limit).keep(is_prime_slow).list(), 3), 1), "мс: перебор делителей")
putln(round(time.test(() -> range(limit).keep(is_prime).list(), 3), 1), "мс: n in primes")
putln(round(time.test(() -> range(limit).keep(is_prime_fast).list(), 3), 1), "мс: sieve[n]")
` }
  },
  {
    id: 'console', name: 'Консольный ввод',
    files: { main: String.raw`// поле «Заготовленный ввод» пустое: программа ждёт строки в окне вывода
putln("Как вас зовут?")
name = request.line()
putln(${BT}Привет, {name}!${BT})

putln("Вводите строки (stop или Ctrl+D - конец):")
request.lines()
    .take_while(_ != "stop")
    ::x -> putln("получено: " + x.upper())
putln("ввод закончен")
` }
  },
  {
    id: 'input', name: 'Ввод: request.lines',
    stdin: '10\n20\n30\nstop\nэто уже не читается',
    files: { main: String.raw`// сумма чисел до слова stop
total = request.lines()
    .take_while(_ != "stop")
    .map(_.int())
    .fold(0, _1 + _2)
putln("сумма: " + total)

// одна следующая строка
rest = request.line()
putln("после stop: " + rest)
` }
  },
  {
    id: 'arrays', name: 'Массивы, строки и *',
    files: { main: String.raw`arr := [1, 2, 3, 4, 5]
arr += 6            // добавить элемент в конец
putln(arr)
arr -= 2            // убрать 2 элемента с конца
putln(arr)
gone = arr.pop(0) // убрать по индексу
putln(arr, "убрали", gone)

// без := исходный массив не меняется: получается новый
putln(arr - 1, arr + 9, arr)
putln([...arr, 0, ...arr])    // раскрытие

putln("ab" * 3)     // ababab
putln([0] * 5)      // [0, 0, 0, 0, 0]

// деструктуризация
[age:, name:] = [age: 18, name: "Kirill"]
putln(name, age)
[q, w] = [1, 2]
putln(q + w)

users = [[18, "Kirill"], [19, "Alena"]] as [age, name]
users::u -> putln(u.name + " " + u.age)
users::u -> putln(u.name)
putln([...users[0], age: 20])

// строки
s = "  Hello, Prism  ".trim()
putln(s.upper(), #s, s.split(", "))
putln("a\nb".lines())

// split() без аргументов делит по пробельным символам
putln("  много   пробелов  ".split())

// копии
x := [[1], [2]]
shallow := x.copy()
deep := x.deepcopy()
x[0][0] := 99
putln(shallow, deep)
` }
  },
  {
    id: 'interpret', name: 'Строки и .interpret()',
    files: { main: String.raw`x = 0
l = "{x} = 0"
putln(l)                 // {x} = 0
putln(l.interpret())     // 0 = 0
putln("\{x\} = 0".interpret())   // {x} = 0

// обратные кавычки: подстановка сразу (то же, что "...".interpret())
name = "Alena"
age = 19
putln(${BT}{name} - {age + 1} через год${BT})
putln(${BT}{range(4).map(_ * _).list()}${BT})

// многострочная строка
text = "первая\nвторая"
putln(text.lines())
` }
  },
  {
    id: 'numbers', name: 'int и float',
    files: { main: String.raw`putln(5, 5.0, type(5), type(5.0))
putln(7 / 2, 10 / 2)         // / всегда float
putln(div(7, 2), div(-7, 2)) // целое деление
putln(7 % 3, 2 ** 10, 2 ** 0.5)
putln(1 == 1.0)               // true

// int не ограничен: большие числа точные
putln(range(1, 26).fold(1, _1 * _2))
putln(2 ** 100)

// преобразования
putln(int(3.9), float(2), "12".int(), "1.5".float())
putln("abc".int() ?? "не int")

// индексы и диапазоны требуют int
a = [10, 20, 30]
putln(a[1])
// print(a[1.0])   // ошибка: индекс - int; используйте a[int(1.0)]
` }
  },
  {
    id: 'time', name: 'Время и ожидание',
    files: { main: String.raw`// time.wait(мс) приостанавливает программу или функцию.
// Внутри функции ждёт только она, остальное продолжает работать.
worker name ms =
    time.wait(ms)
    putln(name + " готов")
    return ms

a = worker("медленный", 300)   // сразу вернул задачу
b = worker("быстрый", 100)
putln("запущено, ждём...")

// await ждёт завершения функции и даёт её результат
putln("итого:", await a + await b)

// тело ::-блока с ожиданием — часть цикла: итерации идут по очереди
[1, 2, 3]::
    time.wait(50)
    putln("шаг", _)

// именованная функция запускается параллельно для каждого элемента;
// await [..] ждёт их все
tick n =
    time.wait(90 - n * 30)
    putln("tick", n)
await [1, 2, 3].map(tick)

// часы
putln("с начала программы, мс:", int(time.program()))
t = time.world()
putln("мировое время:", t.text, "| unix:", t.unix)
putln("местное время:", time.time().text)

// бенчмарк: среднее время по повторам (в мс), по умолчанию 1 повтор
putln("сумма 1000 чисел:", time.test(() -> range(1000).fold(0, _1 + _2), 20), "мс")
putln("ожидание 40 мс:", int(time.test(() -> time.wait(40))))
` }
  },
  {
    id: 'errors', name: 'Ошибки как значения',
    stdin: '12\nabc\n7\nstop',
    files: { main: String.raw`// деление на ноль, неверное число и т.п. возвращают значение типа error
r = 10 / 0
putln(r)
putln(r ?? "по умолчанию")   // ?? подменяет none и error

parsed = request.lines()
    .take_while(_ != "stop")
    .map(_.int())

parsed::v
    v match
        is error -> putln("пропуск: " + v.message)
        else -> putln("число " + v)

// find ничего не нашёл -> none
putln([1, 2, 3].find(_ > 5) ?? "не найдено")
` }
  },
  {
    id: 'modules', name: 'Модули: from("my_lib")',
    files: {
      main: String.raw`lib = from("my_lib")
putln(lib.greet("Kirill"))
putln(lib.square(7))
putln(lib.pi)
`,
      my_lib: String.raw`// всё, что объявлено на верхнем уровне, доступно снаружи
// (имена с _ в начале остаются приватными)
pi = 3.14159
_secret = 42

greet name = "Привет, " + name + "!"
square n = n ** 2
`
    }
  },
  {
    id: 'graph', name: 'Обход дерева: expand, pop',
    stdin: '5 4\n1 2\n1 3\n2 4\n3 5',
    files: { main: String.raw`// ввод: n m, затем m рёбер
[n, m] = request.ints().take(2).list()
edges = request.ints().take(2 * m).chunks(2).list()
adj := [[]] * (n + 1)          // [x] * n копирует элементы: строки независимы
edges :: e ->
    adj[e[0]] += e[1]
    adj[e[1]] += e[0]

// узел - пара [вершина, родитель]: так обход дерева не возвращается назад
kids = p -> adj[p[0]].keep(_ != p[1]).map([_, p[0]])
putln("вглубь: ", [[1, 0]].expand(kids).map(_[0]).list())
putln("вширь:  ", [[1, 0]].expand_bfs(kids).map(_[0]).list())
putln("вход/выход (выход со знаком -):", [[1, 0]].expand(kids, p -> [-p[0], 0]).map(_[0]).list())

// сортировка по составному ключу: сначала по длине, потом по алфавиту
words = ["слон", "кот", "ёж", "лиса", "рысь"]
putln(words.sort([#_, _]))

// стек
st := [1, 2, 3]
top = st.pop()
putln(top, st)
` }
  },
  {
    id: 'pascal', name: 'Треугольник Паскаля',
    files: { main: String.raw`fact n = range(1, n + 1).fold(1, _1 * _2)
choose n k = div(fact(n), fact(k) * fact(n - k))

// после :: имя элемента, затем блок с отступом
range(8)::n
    row = range(n + 1)
        .map(choose(n, _))
        .join(" ")
    putln(" " * (8 - n) + row)
` }
  },
  {
    id: 'rules', name: 'Правила и ошибки',
    files: { main: String.raw`// Раскомментируйте строки по одной и посмотрите на сообщения

x = 1
// x += 1                // ошибка: x - константа

y := 1
y += 1                   // можно: y изменяемая
putln(y)

// y = 5                 // ошибка: y уже изменяемая, нужно :=

// a := [1]
// b = a                 // ошибка: два имени на одно значение; пишите b = a.copy()

// range(3)::par i -> y += i   // ошибка: в ::par нельзя менять внешнее

// {a: 1}                // ошибка: фигурные скобки не используются: объект - [a: 1]

// [[1, 2], [3]] as [a, b]      // ошибка: неравная длина строк схемы

// 5 match
//     is 5 -> print("5")       // ошибка: нет else

// print(_)                     // ошибка: у _ нет функции вокруг

putln("всё в порядке")
` }
  },
  {
    id: 'numbers2', name: 'Биты, математика, потоки',
    files: { main: String.raw`// побитовые операции: & | ^ << >>
putln(5 & 3, 5 | 3, 5 ^ 3, 1 << 10, 1024 >> 3)

// математика
putln(pow(2, 100), pow(3, 200, 1000), gcd(84, 36), divmod(-7, 2))
putln(sin(pi / 2), log2(1024), round(3.14159, 2))
putln((255).str(2), int("ff", 16), ord("a"), chr(100))

// строки
putln("ab" * 3, "7".padl(3, "0"), "x".padr(4, "."))

// новые методы потоков
putln(range(1, 6).scan(_1 + _2).list())            // нарастающий итог
putln(range(3).fmap(n -> [n, n * 10]).list())
putln(range(10).part(_ % 3 == 0))
putln(["ccc", "a", "bb"].min(#_), ["ccc", "a", "bb"].max(#_))
putln([1, 2, 3].cycle().take(7).list())

// граф с циклами: expand_once не заходит в вершину дважды
nbrs = n -> [n % 5 + 1, (n * 2) % 5 + 1]
putln([1].expand_once(nbrs).list())

// присваивание возвращает значение
inc = i -> i += 1
putln(inc(41))

// массив в заголовке функции
swap [a, b] = [b, a]
putln(swap([1, 2]))
` }
  }
];

const EX_EN = [
  {
    id: 'basics', name: 'Basics and schemas',
    files: { main: String.raw`// variables: = constant, := mutable
x = 0
y = "Hello"
putln(x + y) // 0Hello

// an object is a named array: [key: value]
p = [age: 18, name: "Kirill"]

// schema: arrays -> objects
a = [
    [18, "Kirill"]
    [19, "Alena"]
] as [age, name]

b = [
    [1.99, "Yogurt"]
    [0.99, "Bread"]
]
b2 = b as [price, name]

putln(p.age)        // 18
putln(a[0].age)     // 18
putln(b2[1].name)   // Bread
putln(a)

// _ is the parameter of an anonymous function
adults = a.keep(_.age > 18)
putln(adults)
putln(a.find(_.name == "Kirill"))
putln(a.any(_.age > 18))
` }
  },
  {
    id: 'stopnext', name: 'stop and next',
    files: { main: String.raw`// stop ends the loop, next skips to the following element
range(100)::i
    is i % 2 == 0 -> next
    is i > 9 -> stop
    putln(i)

// the same inside a stream stage: next drops the element, stop ends the stream
squares = range(1, 100).map(n ->
    is n % 3 == 0 -> next
    is n > 10 -> stop
    n * n)
putln(squares.list())
` }
  },
  {
    id: 'bfs', name: 'Breadth-first search (queue)',
    files: { main: String.raw`// g[v] is the list of neighbours of vertex v
g = [[1, 2], [3], [3, 4], [5], [5], []]
dist := [-1] * 6
dist[0] := 0
queue := [0]

// the queue grows during the walk: :: also picks up new elements
queue:: v
    g[v].keep(dist[_] < 0) :: u
        dist[u] := dist[v] + 1
        queue += u
putln(dist)
` }
  },
  {
    id: 'early', name: 'Early return from an is branch',
    files: { main: String.raw`// return inside an is branch leaves the whole function, even from nested ::
find_pair target =
    range(1, 10):: a
        range(a, 10):: b
            is a * b == target -> return [a, b]
    return none

putln(find_pair(6))     // the first pair with product 6
putln(find_pair(97))    // none: there is no such pair
` }
  },
  {
    id: 'swap', name: 'Swap a, b := b, a and method references',
    files: { main: String.raw`// multiple assignment: the right side is evaluated first
a := 1
b := 2
a, b := b, a
putln(a, b)

// Fibonacci without a temporary variable
x := 0
y := 1
range(10)::
    putln(x)
    x, y := y, x + y

// a method name without a call is a function reference
putln(["a b", "c d e"].map(split))
putln(["  hi ", " yo"].map(trim))
` }
  },
  {
    id: 'objects', name: 'Arrays and objects [ ]',
    files: { main: String.raw`// array: [1, 2, 3]; object: [key: value]; empty ones: [] and [:]
nums = [1, 2, 3]
user = [name: "Anna", age: 20, tags: ["a", "b"]]
empty = [:]
putln(nums, user, empty, [])
putln(user.name, user.tags[1], nums[0])

// mutable only through :=
u := [name: "Boris"]
u.age := 30          // a field is added on the fly
u.name := "Bob"
putln(u)

// unpacking: [name:, name:] for an object, [a, b, ...rest] for an array
[age:, name:] = user
putln(name, age)
[first, ...rest] = nums
putln(first, rest)
[age: years] = user       // rename while unpacking
putln(years)

// spread
putln([...nums, 4], [...user, age: 21])

// structure check
putln(user has "age", nums has 2)
` }
  },
  {
    id: 'words', name: 'where and select',
    files: { main: String.raw`users = [
    [name: "Anna", age: 20]
    [name: "Boris", age: 15]
    [name: "Vera", age: 31]
]

// where filters, select transforms; a leading .name means _.name
users.keep(.age > 17).map(.name) :: putln

adults = users.keep(_.age > 17)
putln(#adults)

// a chain can be wrapped onto new lines
names = users
    .keep(.age > 17)
    .map(.name.upper())
putln(names)

// the same with methods
putln(users.keep(_.age > 17).map(_.name))
` }
  },
  {
    id: 'funcs', name: 'Functions: headers and _',
    files: { main: String.raw`// header: name parameters = expression
square n = n ** 2
add a b = a + b
putln(square(7), add(1, 2))

// block: "=" ends the line, the body is indented
greet name =
    text = "Hello, {name}!"
    putln(text.interpret())
greet("Kirill")

// anonymous functions: _ , _1, _2
inc = _ + 1
sum = _1 + _2
putln(inc(4), sum(2, 3))
putln(range(1, 6).fold(0, _1 + _2))

// _ in an ordinary call: a whole expression is a function, a bare _ is a partial call
twice(f, x) = f(f(x))
putln(twice(_ * 2, 5))        // 20
add10 = add(10, _)
putln(add10(5))               // 15

// a function is a value: pass its name
putln(range(1, 5).fold(0, add))

// a function by cases: patterns from top to bottom
fact 0 = 1
fact n = n * fact(n - 1)
putln(fact(10))

describe([age: 18]) = "exactly eighteen"
describe([first, ...rest]) = "an array, first is " + first
describe(v) = "something else"
putln(describe([age: 18, x: 1]), describe([7, 8]), describe(5))

// grade: an is chain as the body
grade s = is s >= 90 -> "A"
          is s >= 80 -> "B"
          else -> "C"
putln(grade(95), grade(85), grade(10))
` }
  },
  {
    id: 'ranges', name: 'range, in and slices',
    files: { main: String.raw`// range(end), range(start, end), range(start, end, step); end is excluded
range(5)::putln                  // 0 1 2 3 4
range(1, 10, 3)::putln           // 1 4 7
range(10, 0, -1)::putln          // 10 ... 1
range(0, 100, 2)::putln          // evens up to 98

// a range is a stream: no array is created
putln(range(1, 6).map(_ * _).list())

// in works with a range, a string, an array, an object
putln(range(1, 10) has 5, range(1, 10) has 10, range(0, 10, 2) has 4)
putln("banana" has "an", [1, 2, 3] has 2, [age: 18] has "age")

// chained comparison
x = 7
putln(0 <= x < 10, 0 <= x < 5)

// slices [from..to]: end is excluded, a minus counts from the end
s = "hello"
putln(s[1..4], s[..3], s[-3..])
putln([1, 2, 3, 4, 5, 6][1..3])

// two names after :: are index and value (key and value for an object)
["a", "b"]::i,x -> putln(i, x)
[name: "Kirill", age: 18]::k,v -> putln(k, v)
` }
  },
  {
    id: 'isexpr', name: 'is, when and f:(...)',
    files: { main: String.raw`// an is expression: a condition without if
n = 5
size = is n > 100 -> "big" else -> "small"
putln(size)

// a chain: consecutive is lines work like else if
score = 85
grade = is score >= 90 -> "A"
        is score >= 80 -> "B"
        else -> "C"
putln(grade)

// a branch can be a block: an indented body
is n > 3 ->
    putln("n is greater than three")
    putln("and this is a block")

// in statement position else may be omitted
is n > 3 -> putln("n is greater than three")

// f:(...) binds the arguments and defers the call
job = putln:("deferred")
putln("before the call")
job()

// when: a callback without arguments is called if the condition is true
a = [10, 20]
i = 5
putln:(a[i].name) when i < 2      // not executed: a[i] is not evaluated
putln:("i >= 2") when i >= 2
(() -> putln("lambda")) when true

// safe access: none instead of an error
user = none
putln(user?.name ?? "anonymous")
` }
  },
  {
    id: 'types', name: 'Types and methods',
    files: { main: String.raw`// a type: a name and fields (default values are allowed)
type Point [x, y]
type User [name, age = 18]

p = Point(1, 2)
putln(p, type(p), p is Point)
putln(User("Kirill"), User("Alena", 19))

// a method is an ordinary function; the type of the first parameter picks the case
type Circle [r]
type Rect [w, h]
area(Circle c) = 3 * c.r ** 2
area(Rect [w:, h:]) = w * h
putln(area(Circle(2)), area(Rect(3, 4)))
putln([Circle(1), Rect(2, 5)].map(area))

// dot call: p.f(a) is the same as f(p, a)
dist(Point a, Point b) = (a.x - b.x) ** 2 + (a.y - b.y) ** 2
putln(p.dist(Point(4, 6)))

// methods for built-in types
double n = n * 2
shout s = s.upper() + "!"
putln(5.double(), "hello".shout())

// match by type
describe v = v match
    is Point -> "point"
    is Circle -> "circle"
    is int -> "integer"
    else -> "something"
putln(describe(p), describe(Circle(1)), describe(3), describe("s"))

// only an object from := can be changed in place; a function cannot change a constant
move(Point p, dx, dy) =
    p.x += dx
    p.y += dy
q := Point(0, 0)
q.move(2, 3)
putln(q)
// p.move(1, 1)   // error: p is a constant (declared with =)

// a new copy instead of a change
c := p.copy()
c.x := 100
putln(p, c)
` }
  },
  {
    id: 'match', name: 'match instead of if',
    files: { main: String.raw`l = 4
// no value on the left: the tested value is filled in automatically
l match
    is % 2 == 0 -> putln("Yes")
    else -> putln("No")

// the condition can be written in full
l match
    is l % 2 == 0 -> putln("Yes")
    else -> putln("No")

// several conditions, a block branch
x = 2
x match
    is x > 2 -> putln("3")
    is x > 1 ->
        putln("2")
    else -> putln("0")

// match returns a value
is_even n = n match
    is % 2 == 0 -> true
    else -> false
putln(range(10).keep(is_even).list())

// checks by type and by structure
describe v = v match
    is none -> "empty"
    is error -> "error: " + v.message
    is [age: 18] -> "exactly eighteen"
    is [first, ...rest] -> "an array, first is " + first + ", " + #rest + " more"
    is int -> "an integer"
    is float -> "a float"
    else -> "something else"
putln(describe(none))
putln(describe(10 / 0))
putln(describe([age: 18, name: "Kirill"]))
putln(describe([7, 8, 9]))
putln(describe(42), describe(4.5))
putln(describe("text"))
` }
  },
  {
    id: 'streams', name: 'Streams: range, from, take',
    files: { main: String.raw`// :: runs an action for every element
range(5)::x -> putln(x ** 2)

// a range is a stream: no array is created
putln(range(10).keep(_ % 2 == 0).map(_ * _).list())

// a function becomes an infinite stream through .from(start)
double i = i * 2
double.from(1).take(8)::putln

// until a condition holds
double.from(1).take_while(_ < 100)::putln

// a function with a side effect: the stream calls it itself
l i =
    putln(i)
    return i + 1
l.from(1).take_while(_ < 10)

// reduce: fold a stream into one value
putln(range(1, 11).fold(0, _1 + _2))

// enumerate, zip, sort, chunk, window
["a", "b", "c"]::i,s -> putln(i, s)
putln([3, 1, 2].sort(), [3, 1, 2].sort(-_))
putln(range(3).zip(["x", "y", "z"]))
putln(range(7).chunks(3).list(), range(4).windows(2).list())
putln([1, 2, 3, 4].avg(), [1, 1, 2, 2].uniq())
` }
  },
  {
    id: 'factorial', name: 'Factorial and Fibonacci',
    files: { main: String.raw`// 1. by cases
fact 0 = 1
fact n = n * fact(n - 1)
putln(fact(5))

// 2. stateless: reduce
fact2 n = range(1, n + 1).fold(1, _1 * _2)
putln(fact2(10))

// 3. with mutable state
fact3 num =
    result := 1
    range(1, num + 1)::k -> result *= k
    return result
putln(fact3(5))

// Fibonacci with := and ::
x := 0
y := 1
range(10)::
    putln(x)
    nx = x + y
    x := y
    y := nx

putln("--- stream ---")
// Fibonacci as a stream of pairs
step([a, b]) = [b, a + b]
step.from([0, 1]).take(10).map(_[0])::putln
` }
  },
  {
    id: 'fizz', name: 'FizzBuzz and primes',
    files: { main: String.raw`fizz_buzz n = is n % 15 == 0 -> "FizzBuzz"
               is n % 3 == 0 -> "Fizz"
               is n % 5 == 0 -> "Buzz"
               else -> n
range(1, 21).map(fizz_buzz)::putln

limit = 5000

// simple version: trial division of every candidate
is_prime_slow n = is n < 2 -> false
                  else -> not range(2, n).any(n % _ == 0)
putln(range(100).keep(is_prime_slow).list())

// faster: build the sieve of Eratosthenes once, then only look numbers up
sieve := [true] * (limit + 1)
sieve[0] := false
sieve[1] := false
range(2, limit + 1):: i
    is sieve[i] and i * i <= limit ->
        range(i * i, limit + 1, i):: j
            sieve[j] := false
primes = range(limit + 1).keep(i -> sieve[i]).list()
is_prime n = primes has n
putln(#primes, primes.take(10).list())

// even faster: ask the sieve directly (one array access)
is_prime_fast n = sieve[n]
putln(range(100).keep(is_prime_fast).list() == range(100).keep(is_prime_slow).list())

// time.test(f, repeats) = average time of one run in ms
putln(round(time.test(() -> range(limit).keep(is_prime_slow).list(), 3), 1), "ms for trial division")
putln(round(time.test(() -> range(limit).keep(is_prime).list(), 3), 1), "ms for n in primes")
putln(round(time.test(() -> range(limit).keep(is_prime_fast).list(), 3), 1), "ms for sieve[n]")
` }
  },
  {
    id: 'console', name: 'Console input',
    files: { main: String.raw`// the "Prepared input" field is empty: the program waits for lines in the output window
putln("What is your name?")
name = request.line()
putln(${BT}Hello, {name}!${BT})

putln("Type lines (stop or Ctrl+D ends the input):")
request.lines()
    .take_while(_ != "stop")
    ::x -> putln("received: " + x.upper())
putln("input finished")
` }
  },
  {
    id: 'input', name: 'Input: request.lines',
    stdin: '10\n20\n30\nstop\nthis is no longer read',
    files: { main: String.raw`// the sum of numbers up to the word stop
total = request.lines()
    .take_while(_ != "stop")
    .map(_.int())
    .fold(0, _1 + _2)
putln("sum: " + total)

// one more line
rest = request.line()
putln("after stop: " + rest)
` }
  },
  {
    id: 'arrays', name: 'Arrays, strings and *',
    files: { main: String.raw`arr := [1, 2, 3, 4, 5]
arr += 6            // append an element
putln(arr)
arr -= 2            // remove 2 elements from the end
putln(arr)
gone = arr.pop(0) // remove by index
putln(arr, "removed", gone)

// without := the original array is not changed: a new one is made
putln(arr - 1, arr + 9, arr)
putln([...arr, 0, ...arr])    // spread

putln("ab" * 3)     // ababab
putln([0] * 5)      // [0, 0, 0, 0, 0]

// destructuring
[age:, name:] = [age: 18, name: "Kirill"]
putln(name, age)
[q, w] = [1, 2]
putln(q + w)

users = [[18, "Kirill"], [19, "Alena"]] as [age, name]
users::u -> putln(u.name + " " + u.age)
users::u -> putln(u.name)
putln([...users[0], age: 20])

// strings
s = "  Hello, Prism  ".trim()
putln(s.upper(), #s, s.split(", "))
putln("a\nb".lines())

// split() without arguments splits on whitespace
putln("  many   spaces  ".split())

// copies
x := [[1], [2]]
shallow := x.copy()
deep := x.deepcopy()
x[0][0] := 99
putln(shallow, deep)
` }
  },
  {
    id: 'interpret', name: 'Strings and .interpret()',
    files: { main: String.raw`x = 0
l = "{x} = 0"
putln(l)                 // {x} = 0
putln(l.interpret())     // 0 = 0
putln("\{x\} = 0".interpret())   // {x} = 0

// backticks: substitution right away (same as "...".interpret())
name = "Alena"
age = 19
putln(${BT}{name} - {age + 1} next year${BT})
putln(${BT}{range(4).map(_ * _).list()}${BT})

// a multi-line string
text = "first\nsecond"
putln(text.lines())
` }
  },
  {
    id: 'numbers', name: 'int and float',
    files: { main: String.raw`putln(5, 5.0, type(5), type(5.0))
putln(7 / 2, 10 / 2)         // / is always float
putln(div(7, 2), div(-7, 2)) // integer division
putln(7 % 3, 2 ** 10, 2 ** 0.5)
putln(1 == 1.0)               // true

// int is unbounded: big numbers are exact
putln(range(1, 26).fold(1, _1 * _2))
putln(2 ** 100)

// conversions
putln(int(3.9), float(2), "12".int(), "1.5".float())
putln("abc".int() ?? "not an int")

// indexes and ranges require int
a = [10, 20, 30]
putln(a[1])
// print(a[1.0])   // error: an index is an int; use a[int(1.0)]
` }
  },
  {
    id: 'time', name: 'Time and waiting',
    files: { main: String.raw`// time.wait(ms) pauses the program or a function.
// Inside a function only that function waits, the rest keeps running.
worker name ms =
    time.wait(ms)
    putln(name + " is ready")
    return ms

a = worker("slow", 300)   // returned a task at once
b = worker("fast", 100)
putln("started, waiting...")

// await waits for a function to finish and gives its result
putln("total:", await a + await b)

// the body of a ::-block with waiting is part of the loop: iterations go one by one
[1, 2, 3]::
    time.wait(50)
    putln("step", _)

// a named function runs in parallel for every element;
// await [..] waits for all of them
tick n =
    time.wait(90 - n * 30)
    putln("tick", n)
await [1, 2, 3].map(tick)

// clocks
putln("since program start, ms:", int(time.program()))
t = time.world()
putln("world time:", t.text, "| unix:", t.unix)
putln("local time:", time.time().text)

// benchmark: average time over repeats (in ms), 1 repeat by default
putln("sum of 1000 numbers:", time.test(() -> range(1000).fold(0, _1 + _2), 20), "ms")
putln("waiting 40 ms:", int(time.test(() -> time.wait(40))))
` }
  },
  {
    id: 'errors', name: 'Errors as values',
    stdin: '12\nabc\n7\nstop',
    files: { main: String.raw`// division by zero, an invalid number etc. return a value of type error
r = 10 / 0
putln(r)
putln(r ?? "default")   // ?? replaces none and error

parsed = request.lines()
    .take_while(_ != "stop")
    .map(_.int())

parsed::v
    v match
        is error -> putln("skipped: " + v.message)
        else -> putln("number " + v)

// find found nothing -> none
putln([1, 2, 3].find(_ > 5) ?? "not found")
` }
  },
  {
    id: 'modules', name: 'Modules: from("my_lib")',
    files: {
      main: String.raw`lib = from("my_lib")
putln(lib.greet("Kirill"))
putln(lib.square(7))
putln(lib.pi)
`,
      my_lib: String.raw`// everything declared at the top level is visible outside
// (names starting with _ stay private)
pi = 3.14159
_secret = 42

greet name = "Hello, " + name + "!"
square n = n ** 2
`
    }
  },
  {
    id: 'graph', name: 'Tree walk: expand, pop',
    stdin: '5 4\n1 2\n1 3\n2 4\n3 5',
    files: { main: String.raw`// input: n m, then m edges
[n, m] = request.ints().take(2).list()
edges = request.ints().take(2 * m).chunks(2).list()
adj := [[]] * (n + 1)          // [x] * n copies elements: the rows are independent
edges :: e ->
    adj[e[0]] += e[1]
    adj[e[1]] += e[0]

// a node is a [vertex, parent] pair: so the tree walk never goes back
kids = p -> adj[p[0]].keep(_ != p[1]).map([_, p[0]])
putln("depth-first: ", [[1, 0]].expand(kids).map(_[0]).list())
putln("breadth-first:", [[1, 0]].expand_bfs(kids).map(_[0]).list())
putln("enter/exit (exit is negative):", [[1, 0]].expand(kids, p -> [-p[0], 0]).map(_[0]).list())

// sorting by a composite key: first by length, then alphabetically
words = ["moose", "cat", "ox", "lynx", "fox"]
putln(words.sort([#_, _]))

// stack
st := [1, 2, 3]
top = st.pop()
putln(top, st)
` }
  },
  {
    id: 'pascal', name: "Pascal's triangle",
    files: { main: String.raw`fact n = range(1, n + 1).fold(1, _1 * _2)
choose n k = div(fact(n), fact(k) * fact(n - k))

// after :: comes the element name, then an indented block
range(8)::n
    row = range(n + 1)
        .map(choose(n, _))
        .join(" ")
    putln(" " * (8 - n) + row)
` }
  },
  {
    id: 'rules', name: 'Rules and errors',
    files: { main: String.raw`// Uncomment the lines one by one and look at the messages

x = 1
// x += 1                // error: x is a constant

y := 1
y += 1                   // fine: y is mutable
putln(y)

// y = 5                 // error: y is already mutable, use :=

// a := [1]
// b = a                 // error: two names for one value; write b = a.copy()

// range(3)::par i -> y += i   // error: ::par cannot change outer variables

// {a: 1}                // error: braces are not used: an object is [a: 1]

// [[1, 2], [3]] as [a, b]      // error: rows of the schema have unequal length

// 5 match
//     is 5 -> print("5")       // error: no else

// print(_)                     // error: _ has no function around it

putln("everything is fine")
` }
  },
  {
    id: 'numbers2', name: 'Bits, math, streams',
    files: { main: String.raw`// bitwise operations: & | ^ << >>
putln(5 & 3, 5 | 3, 5 ^ 3, 1 << 10, 1024 >> 3)

// math
putln(pow(2, 100), pow(3, 200, 1000), gcd(84, 36), divmod(-7, 2))
putln(sin(pi / 2), log2(1024), round(3.14159, 2))
putln((255).str(2), int("ff", 16), ord("a"), chr(100))

// strings
putln("ab" * 3, "7".padl(3, "0"), "x".padr(4, "."))

// newer stream methods
putln(range(1, 6).scan(_1 + _2).list())            // running total
putln(range(3).fmap(n -> [n, n * 10]).list())
putln(range(10).part(_ % 3 == 0))
putln(["ccc", "a", "bb"].min(#_), ["ccc", "a", "bb"].max(#_))
putln([1, 2, 3].cycle().take(7).list())

// a graph with cycles: expand_once never enters a vertex twice
nbrs = n -> [n % 5 + 1, (n * 2) % 5 + 1]
putln([1].expand_once(nbrs).list())

// assignment returns a value
inc = i -> i += 1
putln(inc(41))

// an array in a function header
swap [a, b] = [b, a]
putln(swap([1, 2]))
` }
  }
];

const EXAMPLES = { ru: EX_RU, en: EX_EN };
