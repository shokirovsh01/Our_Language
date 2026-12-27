# Библиотеки ZYRON

Все 27 модулей работают в VM ZYRON. Для полной сборки на Linux
используются C17, GLib/GIO, Jansson, SQLite, libsoup 3 и GTK 3.
Python не требуется ни для сборки CLI, ни для запуска модулей.
Базовая команда make сохраняет минимальный вариант с asyncio.
Команды для Ubuntu 24.04

    sudo apt install build-essential pkg-config libjansson-dev libsoup-3.0-dev libgtk-3-dev libsqlite3-dev glib-networking
    make -j3 native
    build/native/zyron run examples/stdlib/demo.zy -I stdlib

Альтернативная сборка с CMake

    cmake -S . -B build/cmake-native -DZYRON_NATIVE=ON
    cmake --build build/cmake-native --target zyron -j3

Для переноса программы нужны совместимые CLI, системные библиотеки
и каталог модулей. В бинарнике расширения VS Code 0.2.2 новых функций нет.
Старые версии VM не исполняют байт-код с новыми встроенными функциями.

## Что доступно

| Модули | Возможности первой версии |
| --- | --- |
| math, random | Степени, округление, тригонометрия, выбор и генерация чисел |
| time, datetime | Системные и монотонные часы, блокирующий sleep в мс, даты UTC |
| os, env, fs, path | Каталоги, переменные окружения, чтение и перезапись UTF-8, пути |
| json, csv, string, regex, collections | Сериализация, строки, регулярные выражения, подсчёт и удаление повторов |
| http, socket | HTTP(S) GET, JSON POST, DNS, обмен текстом TCP до EOF |
| sqlite, zyorm | SQL с параметрами, сохранение JSON-записи и поиск по ID в SQLite |
| logging, testing | Вывод в stderr, проверка равенства с исключением |
| crypto, uuid | SHA-256, HMAC-SHA256, случайные токены, UUID v4 |
| zyweb | Локальный HTTP-сервер со статическими JSON-маршрутами и ответами на POST |
| zygui, zygame | Окно с текстом, проверка пересечений, мини-игра с управлением мышью |
| zybot | getMe, sendMessage и разбор текста Telegram Update |
| zypm | Установка локального файла .zy без перезаписи и список модулей |

Это стартовые API. У zyweb пока нет пользовательских обработчиков, у zyorm
нет миграций, у zypm нет сетевого реестра или разрешения зависимостей.
Пример установки локального модуля в каталог vendor

    use zypm
    show(zypm.install("my_module.zy", "vendor"))
    show(zypm.modules("vendor"))

При следующем запуске добавьте -I vendor. Импорт ищет файлы рядом с
программой раньше путей -I. Запускайте только доверенный код. Сборка
native имеет доступ к файлам, сети и окружению. Токены храните вне исходников.
Внешние запросы Telegram при тестировании не выполняются.

## Ограничения

Нативные вызовы синхронные и блокируют VM. Для таймеров используйте
await asyncio.sleep(ms). На границе копируются nil, логические, числа,
текст, списки и словари. Результаты SQL должны быть без BLOB. Глубина
вложенности ограничена 32. HTTP и TCP читают до 4 МиБ текста UTF-8.
Ошибка хоста переходит в RuntimeError, доступный в rescue.

## Проверка

    make -j2 native
    make -j2 test
    bash tests/asyncio/run.sh build/zyron
    sudo apt install xvfb xauth socat
    xvfb-run -a bash tests/stdlib/check.sh

Тесты используют временную папку и loopback. ASan и UBSan проверяют
полный CLI с частой сборкой мусора. LeakSanitizer включён в базовой
сборке и выключен для процесса с GTK. Вызовы проходят через таблицу
src/stdlib/api.def. При передаче словарей используются текстовые ключи.
collections.count работает напрямую с ключами VM. Проверка типов и
ошибки нативных функций доступны в rescue. Текстовые параметры API
системных библиотек не поддерживают встроенный нулевой байт.

## Справочник функций native

- **collections** — `count(items)`, `unique(items)`
- **crypto** — `sha256(s)`, `hmac(key, s)`, `token(size)`
- **csv** — `loads(s)`, `dumps(rows)`
- **datetime** — `now()`, `format(stamp, fmt)`
- **env** — `get(name)`
- **fs** — `read(p)`, `write(p, s)`, `exists(p)`
- **http** — `get(url)`, `post(url, data)`
- **json** — `loads(s)`, `dumps(value)`
- **logging** — `info(s)`, `warning(s)`
- **math** — `sqrt(x)`, `sin(x)`, `cos(x)`, `pow(x, y)`, `floor(x)`, `ceil(x)`, `pi()`
- **os** — `cwd()`, `platform()`, `listdir(folder)`
- **path** — `join(a, b)`, `basename(p)`, `dirname(p)`, `absolute(p)`
- **random** — `integer(low, high)`, `choice(items)`, `unit()`
- **regex** — `matches(pattern, s)`, `findall(pattern, s)`, `replace(pattern, replacement, s)`
- **socket** — `exchange(host, port, message)`, `resolve(host)`
- **sqlite** — `execute(p, query, params)`
- **string** — `upper(s)`, `lower(s)`, `strip(s)`, `split(s, sep)`, `join(sep, items)`, `replace(s, old, new)`
- **testing** — `equal(a, b)`
- **time** — `now()`, `monotonic()`, `sleep(ms)`
- **uuid** — `v4()`
- **zybot** — `me(token)`, `send(token, chat, msg)`, `message(update)`
- **zygame** — `play(width, height, ms)`, `collides(a, b)`
- **zygui** — `window(title, message, ms)`
- **zyorm** — `save(p, table, record)`, `find(p, table, key)`
- **zypm** — `install(source, folder)`, `modules(folder)`
- **zyweb** — `serve(routes, port, count)`

## asyncio for ZYRON

Build the compiler from this branch with GNU Make on Linux. The older VS Code
binary lacks the timer builtins. From the repository root run

    make -j2
    build/zyron run tests/asyncio/main.zy -I stdlib
    bash tests/asyncio/run.sh build/zyron

Example

```zy
use asyncio
async func worker(x):
    await asyncio.sleep(10)
    give x + 1
show(await asyncio.gather([worker(1), worker(2)]))
```

ZYRON schedules an async call immediately. create_task(task) and run(task)
validate and return the same handle. Use await at module level. No nested loop.
sleep(ms) uses a monotonic timer (whole milliseconds, 0 through 2147483647).
cancel(task) requests cooperative cancellation. timeout(task, ms) cancels
the task on expiry, so rescue can intercept CancelledError. No preemption.
Cancellation does not propagate to other independently scheduled tasks.
The VM drains remaining work before exit.

gather(list) returns results in input order, wait(list) returns the handles.
Both snapshot the list at first execution and propagate the first error
encountered in input order. Other jobs keep running. Observe their errors too.

Queue() is unbounded FIFO with await put(x), await get() and qsize().
Lock() and Semaphore(n) have await acquire() and synchronous release().
Use ensure to release a held permit. Event() has set(), clear(), is_set()
and await wait(). Contended primitives retry on a 1 ms timer, without fairness
guarantees. Use timeout for waits that may never be signalled.
