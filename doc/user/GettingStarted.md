# Перша інтеграція: від свого класу до працюючого API

[User guide](README.md) · [Documentation index](../README.md) · [API cheatsheet](API-CHEATSHEET.md)

[API Map](APIOverview.md) допоможе вибрати Native, Encoded, Codec або Resource
до проходження інтеграції. Якщо потрібний лише DTO ↔ bytes, перейдіть одразу
до [Codec](CodecAndWorkspace.md) та [Codec.cpp](../../examples/user_guide/Codec.cpp).

Цей маршрут розрахований на програміста, який уже має C++ клас пристрою й хоче
підключити telemetry до прошивки або desktop-застосунку. Пройдіть його зверху
донизу один раз; потім використовуйте [шпаргалку](API-CHEATSHEET.md).

Для копіювання є повні програми:

- [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp): один local Field,
  Command і Service; без Model/Workspace, transport чи files.
- [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp): перші Field,
  Command і Service в одній групі, named handles і шлях члена в одному файлі.
- [group_tree](../../examples/group_tree/README.md): пристрій із файлів гілок,
  вкладені групи, handles і descriptor, який отримує host.
- [Device integration](../../examples/device_integration/README.md): клас,
  простий facade, файли та приймання порцій даних у різних файлах; модель
  на дереві груп.

## Навігація

- [Крок 1. Оберіть, як застосунок звертатиметься до даних](#крок-1-оберіть-як-застосунок-звертатиметься-до-даних)
- [Крок 2. Підключіть source та include paths](#крок-2-підключіть-source-та-include-paths)
- [Крок 3. Спочатку зберіть готову програму на хості](#крок-3-спочатку-зберіть-готову-програму-на-хості)
- [Крок 4. Напишіть application methods](#крок-4-напишіть-application-methods)
- [Крок 5. Покладіть endpoints у групу](#крок-5-покладіть-endpoints-у-групу)
- [Крок 6. Оголосіть handles і перевірте результат](#крок-6-оголосіть-handles-і-перевірте-результат)
- [Крок 7. Розкладіть великий пристрій на гілки](#крок-7-розкладіть-великий-пристрій-на-гілки)
- [Крок 8. Виберіть доступ залежно від наявної інформації](#крок-8-виберіть-доступ-залежно-від-наявної-інформації)
- [Крок 9. Рознесіть application і metadata по своїх файлах](#крок-9-рознесіть-application-і-metadata-по-своїх-файлах)
- [Крок 10. Підключіть transport або files](#крок-10-підключіть-transport-або-files)
- [Контрольний список першої інтеграції](#контрольний-список-першої-інтеграції)
- [Runtime ID і local tables](#runtime-id-і-local-tables)

## Крок 1. Оберіть, як застосунок звертатиметься до даних

| Ваш сценарій | Що підключити | Перший виклик |
| --- | --- | --- |
| Бізнес-логіка у цій самій програмі | Model із групи; named handles або шляхи | `config.read()`, `ts::read<model, "device/Config">()` |
| Власний UART/TCP протокол передає ID та bytes | Model + `ModelView` adapter; buffers і Workspace | `ts::readFieldEncoded(model.view(), id, output, workspace)` |
| Треба encode/decode DTO без endpoint-ів | `<telemetry/codec/Codec.hpp>`, object і bytes | `telemetry::decode(bytes, existingObject)` |
| Клієнт читає файли або ви додаєте settings/log/calibration provider | `resource::FileSystem`; за потреби generic file protocol | `fs[0].read(cursor, output)` |
| Клієнт має сам дізнатися структуру telemetry | `Model` + Descriptor provider; live доступ через Encoded/RPC або окремий Values provider | Отримати Descriptor; далі `client.endpoint("device/Config")` або READ `/telemetry/values.bin` |
| Клієнт без SDK, будь-якою мовою | TCP server пристрою; descriptor дає IDs і розміри | [Reading a Field without the SDK](ReadingAFieldByHand.md) |

Можна використовувати всі ці варіанти в одному застосунку. Поле лишається
прив'язаним до того самого getter/setter; спосіб звернення до нього вибираєте
у місці виклику. Для звичайного C++ виклику файли й transport не потрібні.

`Model` об'єднує групи й формує опис їхніх типів. Він не володіє об'єктом
пристрою, не зберігає всі live values і не запускає окрему задачу.

## Крок 2. Підключіть source та include paths

Потрібен C++20. Qt, HAL, RTOS і мережева бібліотека не є залежностями core.
Для CMake та встановленого пакета спочатку оберіть потрібні
[Telemetry components](../Modules.md#cmake): targets додають свої include paths
і залежності самі. Ручні source/include списки нижче призначені для CubeIDE
та інших build-проєктів, де ви не використовуєте ці targets.
Збережіть структуру vendor-папок і їхні ліцензії. Для повного telemetry API
додайте include paths:

```text
<telemetry-root>/lib
<telemetry-root>/lib/boost_pfr/include
<telemetry-root>/lib/magic_enum
```

Тоді public include виглядає так:

```cpp
#include <telemetry/Telemetry.hpp>
```

Compiled частини `core` (ModelView adapter, явний ABI guard, ReadMany) не
перелічені тут вручну: перелік вичерпний лише в згенерованому файлі
`share/telemetry/manual-integration/manual-integration.md` (поле `sources`
компонента `core`; CMake будує його з тих самих викликів, що й сам компонент,
див. [Manual integration](../ManualIntegration.md) і таблицю компонентів у
[Modules](../Modules.md#components)).

Пристрій, який обслуговує host через `tcp::DeviceServer` (TCP або COBS на
UART), включає один header `<telemetry/Device.hpp>`. Без CMake, наприклад у
проєкті STM32CubeIDE, замість переліку sources додайте один файл:

```text
lib/telemetry/DeviceSources.cpp
```

Він компілює всі потрібні sources. З `-ffunction-sections -fdata-sections
-Wl,--gc-sections` у прошивку потрапляє лише те, що пристрій використовує.
CMake-проєкт натомість бере компонент `device` і лінкує `Telemetry::device`.

`Adapter.cpp` реалізує чотири compiled encoded операції. Native виклики
через handles і шляхи залишаються template API. `StructuredAbi.cpp` потрібний для ABI
boundary, коли він використовується. Не додавайте ті самі sources двічі
через власний список і згенерований список одночасно.

Local Native та direct catalog index calls не потребують цих `.cpp` самі
по собі. [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) лінкується
без compiled sources. Explicit `requireStructuredAbi()` — окрема залежність
від `StructuredAbi.cpp`; компонент `core` вже включає його. Header-only calls
все одно мають compile-time type/reflection dependencies; це не Flash-size обіцянка.

Додаткові модулі підключаються за потреби:

| Модуль | Include / compiled source |
| --- | --- |
| Standalone DTO codec | `<telemetry/codec/Codec.hpp>`, header-only |
| Generic filesystem і готові bytes | `<resource/Resource.hpp>`, core header-only |
| LIST/STAT/READ/WRITE/SAVE packets | `<resource/protocol/Protocol.hpp>`, `lib/resource/protocol/Protocol.cpp` |
| Telemetry Descriptor/Values files | Headers у `integration/telemetry/v3`, `lib/integration/telemetry/v3/detail/Values.cpp` |
| Optional RPC mailbox | `<integration/telemetry/v3/RpcMailbox.hpp>`, `lib/integration/telemetry/v3/RpcMailbox.cpp`, разом із telemetry sources |
| Optional Bind/Exchange example | `examples/structured_protocol/Bind.cpp` та `Exchange.cpp`, разом з telemetry sources |

Для проєкту без CMake список sources, include directories і definitions для
обраних компонентів генерує CMake (компоненти `core`, `resource_adapter`,
`rpc_server` тощо); покрокова інструкція для STM32CubeIDE:
[Adding the SDK to a project without CMake](../ManualIntegration.md).
Descriptor/Values-only збірка (`resource_adapter`) не компілює RPC source.
Для native telemetry без files достатньо компонента `core`.
Є [готовий CMake example](../../examples/device_integration/CMakeLists.txt);
це build прикладу, а не вимога переводити вашу прошивку на CMake.

## Крок 3. Спочатку зберіть готову програму на хості

Виконуйте команди з кореня `telemetry`, де лежить головний `README.md`:

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-doc-examples
```

На Windows передайте встановлений compiler:

```powershell
python tests/docs/run.py `
  --cxx 'C:/Qt/Tools/mingw1310_64/bin/g++.exe' `
  --build-dir 'C:/Temp/telemetry-doc-examples'
```

Шлях до compiler вище — приклад Qt MinGW kit; замініть його на свій. Runner
збирає та виконує повні програми з asserts і друкує завершення кожної. Output
directory може бути поза checkout. Наявність `.exe` сама не означає успішний
запуск: команда має завершитися без помилки, і перевірки повинні пройти.

Для ручної збірки лише QuickStart на Linux:

```sh
g++ -std=c++20 -O2 -UNDEBUG \
  -Ilib -Ilib/boost_pfr/include -Ilib/magic_enum \
  examples/user_guide/QuickStart.cpp \
  lib/telemetry/abi/StructuredAbi.cpp \
  lib/telemetry/model/Adapter.cpp \
  -o /tmp/telemetry-quickstart
/tmp/telemetry-quickstart
```

Успішний QuickStart нічого не друкує. Він перевіряє write, read, Service і
Command через assertions. Після цього міняйте application class, а build
settings та library paths залиште ті самі.

## Крок 4. Напишіть application methods

У [QuickStart](../../examples/user_guide/QuickStart.cpp) вже є `Device`,
`Config`, `Snapshot` та `device`. Вони є звичайним application кодом:

```cpp
Config read() const noexcept;
telemetry::WriteResult write(const Config& next) noexcept;
telemetry::CommandResult reset() noexcept;
Snapshot sample() const noexcept;
```

Це декларації методів усередині `Device`, а не окремі global functions.
Getter читає state, setter застосовує новий state, Command виконує дію,
Service повертає відповідь. У setter перевіряйте прикладні правила до
зміни state; повертайте `InvalidValue`, якщо нове значення неприйнятне.

| Хочете оголосити | Сигнатура callback | Що повертає native telemetry API |
| --- | --- | --- |
| Read-only Field | `T getter() noexcept` | `std::optional<T>` |
| Read/write Field | Getter + `WriteResult setter(T)` або `setter(const T&)` | Optional value / `WriteResult` |
| Великий Field без result copy | `const T& getter() noexcept` | `BorrowedValue<T>` |
| Command без запиту | `CommandResult action() noexcept` | `CommandResult` |
| Command із запитом | `CommandResult action(const Request&) noexcept` | `CommandResult` |
| Service | `Response query(const Request&) noexcept` | `ServiceResult<Response>` |
| Service, який може відмовити | `ServiceResult<Response> query(...) noexcept` | Той самий owning result |
| Service з існуючим response object | `const Response& query(...) noexcept` | `BorrowedServiceResult<Response>` |

У таблиці скорочені setter signatures теж мають бути `noexcept`. Request у
Command/Service — один aggregate struct або відсутній; Response Service —
aggregate struct або void. Field допускає bool, числа, enum, `std::array` та
підтримуваний aggregate. Якщо потрібно передати кілька аргументів команді,
складіть їх у `Request`, а не створюйте variadic callback.

Типи задає сигнатура функції. Назви додає declaration. Діапазон, unit і default
додаються опціями після binding, `ts::field("Gain", gain).range(0, 10).unit("V/V")`
([Value limits](ValueLimits.md)); `.step()` додає крок редактора. These are advisory metadata for
clients: nothing on the device checks a value against them. A setter, or `.check()` on a Field bound
to a variable, refuses a value; a variable Field with a `range()` and no check stores a value outside
the range and answers `Applied`. Persistence не є параметром цього API.
Докладні [типи й форми binding](NativeApi.md) можна прочитати після першого
працюючого прикладу.

<a id="крок-5-оголосіть-local-tables"></a>

## Крок 5. Покладіть endpoints у групу

Цей фрагмент використовує `device` і methods із QuickStart:

```cpp
namespace ts = telemetry;

inline constexpr auto branch = ts::group("device",
    ts::field<&Device::read, &Device::write>("Config", device),
    ts::command<&Device::reset>("Reset", device),
    ts::service<&Device::sample>("Sample", device));
inline constexpr ts::Model model{branch};
```

Не пишіть цей fragment вдруге поверх тих самих declarations у QuickStart.
Він показує частину повної програми, яку треба замінити своїми methods.

Група тримає Fields, Commands і Services поруч, як папка — файли. Назва в
групі унікальна серед усього, що група містить, і не має `/ . [ ] \`; тому
кожен endpoint має один шлях: `device/Config`, `device/Reset`. Таблиць,
позицій і IDs писати не треба: Model розгортає групи під час компіляції.
Порушення правил назв — build error у тому `ts::group`, що його порушує.

Об'єкт `device` має існувати довше за Model і виклики. Model не копіюють і
не переміщують. `inline constexpr` підходить для header; один named
`constexpr` у `.cpp` підходить для прихованої реалізації.

<a id="крок-6-викличте-native-api-й-перевірте-результат"></a>

## Крок 6. Оголосіть handles і перевірте результат

```cpp
inline constexpr auto config = ts::endpoint<model, "device/Config">;
inline constexpr auto reset = ts::endpoint<model, "device/Reset">;
inline constexpr auto sample = ts::endpoint<model, "device/Sample">;

const auto changed = config.write(Config{240.0f, true});
if (changed == ts::WriteResult::Applied) {
    const auto value = config.read();
    if (value) {
        const float voltage = value->voltage;
        // Використати voltage у application logic.
        (void)voltage;
    }
}

const auto reply = sample.call();
if (reply.hasValue()) {
    const Snapshot& snapshot = reply.value();
    (void)snapshot;
}

const auto resetStatus = reset.call();
const auto voltage = ts::read<model, "device/Config.voltage">(); // член, без handle
```

Handle розв'язує шлях один раз, там, де його оголошено: шлях, що нічого не
називає, — build error у цьому рядку. Handle — порожній object; виклик
компілюється в той самий код, що typed доступ за позицією, і текст шляху не
потрапляє в image. `ts::read`, `ts::write` і `ts::call` із шляхом дають
разовий доступ без handle. Член Field лише читається: getter виконується для
всього Field, а запис члена був би прихованим read-modify-write.

`read()` не повертає fake zero при unavailable getter. Перевіряйте optional
або borrowed view. `ServiceResult` перевіряйте через `if (reply)` (або `hasValue()`) і `status()`;
він має інший інтерфейс, ніж `std::optional`. `Executed`, `Applied` та
`ServiceStatus::Ok` — різні success statuses своїх сімейств.

Якщо ці операції виконуються у вашій application task, на цьому можна
зупинитися. Немає потреби кодувати native виклик у wire bytes; синхронізація
доступу між tasks залишається відповідальністю застосунку.

<a id="крок-7-додайте-каталоги-якщо-потрібні-global-ids"></a>

## Крок 7. Розкладіть великий пристрій на гілки

Кожна підсистема отримує свій файл гілки: один вираз `ts::group(...)`, у
якому групи вкладаються. Один файл композиції монтує гілки й оголошує handles:

```cpp
// adc/AdcTelemetry.hpp
inline constexpr auto branch = ts::group("adc",
    ts::group("channel1", ts::field<&gain<0>, &setGain<0>>("Gain")),
    ts::field<&config, &setConfig>("Config"));

// Telemetry.hpp
inline constexpr ts::Model model{adc::tlm::branch, metrology::tlm::branch};
inline constexpr auto gain1 = ts::endpoint<model, "adc/channel1/Gain">;
```

Повна програма — [group_tree](../../examples/group_tree/README.md).

Клієнт адресує endpoint тим самим шляхом. На wire endpoint має PackedId:
позицію групи в дереві (pre-order) і позицію endpoint серед endpoints його
сімейства в цій групі. Код пристрою бере ID зі шляху, а не пише його:
`ts::idOf<model, "adc/channel1/Gain">()` або `gain1.id` (тут `1:0`,
`0x00010000`). Command і Service мають окремі ID spaces: однаковий packed
integer може позначати Field, Command і Service.

Додавання чи перестановка груп і endpoints змінює IDs після них. Клієнти
порівнюють fingerprint descriptor перед операціями й знаходять endpoint за
шляхом; [клієнт без SDK](ReadingAFieldByHand.md) зберігає ID разом із
fingerprint. Файлові індекси — ще один незалежний простір, не telemetry IDs.

## Крок 8. Виберіть доступ залежно від наявної інформації

| У цьому місці коду відомо | Приклад | Для чого |
| --- | --- | --- |
| Шлях compile-time, endpoint потрібен часто | `config.read()`, `config.write(next)`, `reset.call()` | Internal firmware logic через named handle |
| Шлях compile-time, разовий доступ | `ts::read<model, "device/Config">()`, `ts::call<model, "device/Reset">()` | Той самий виклик без оголошення handle |
| Член або елемент Field | `ts::read<model, "device/Config.voltage">()` | Одне значення зі struct чи масиву |
| ID відомого endpoint | `ts::idOf<model, "device/Config">()`, `config.id` | Власний протокол, лог або клієнт без SDK |
| Runtime ID та wire payload | `writeFieldEncoded(model.view(), runtimeId, bytes, workspace)` | Transport callback після складання frame |

Runtime ID приходить із пакета, тому його обробляє encoded API:
`readFieldEncoded`, `writeFieldEncoded`, `executeCommandEncoded` і
`callServiceEncoded` над `model.view()`. Вони перевіряють ID, точну довжину
payload і scratch до виклику callback. [Encoded access](Model.md#encoded-api-catalog-index-або-modelview)
описує результати; [WireV3](../WireV3.md#request-and-reply-frames-teq1-v1) —
frames, які несуть ці операції.

Runtime selection без wire encoding (`readAs`, `writeAs`, `visit`,
`call`/`callRaw` за runtime ID) іде через `model.fields()`, `model.commands()` і
`model.services()`; розділ [Runtime ID і local tables](#runtime-id-і-local-tables).

## Крок 9. Рознесіть application і metadata по своїх файлах

Практичний розподіл для невеликого пристрою:

```text
Device.hpp / Device.cpp   — state та methods, прикладні перевірки
Api.hpp / Api.cpp         — stable Model (групи) і public facade
main.cpp                 — host demonstration; у прошивці це ваші tasks
```

У header facade можна віддати `ModelView`, `FileSystemView` або прості
application functions. Таблиці та довгі template types лишаються у `.cpp`.
Якщо інший модуль має викликати handles чи `ts::read<model, path>()`, йому
потрібна declaration constexpr Model; приховування її за `ModelView` залишає
runtime API. Це вибір межі модуля, не втрата доступу до тих самих endpoints.

Повний [multi-file example](../../examples/device_integration/README.md)
показує цей розподіл і перевіряє виклики з `main.cpp`.

## Крок 10. Підключіть transport або files

Для TCP є готовий сервер, який відкривають хости SDK (Qt `ConnectionSession`,
CLI, клієнт): один об'єкт `tcp::DeviceServer` з компонента `device_server`
збирає descriptor, `session.bin`, ReadMany, Batch, ваші файли й, за бажанням,
push (`subscribe.bin`). Ви лише передаєте йому байти з сокета й надсилаєте те,
що він повертає; `accept()` на кожне нове з'єднання. Див.
[lib/integration/tcp/README.md](../../lib/integration/tcp/README.md#the-ready-way-deviceserver).

Власний протокол для UART/TCP та optional files розбирає
[transport walkthrough](TransportWalkthrough.md). Він проходить шлях
receive chunk → complete frame → processor → reply і пояснює, як клієнт
знаходить index файла та читає його порціями.

Для кількох tasks і реального device state читайте
[application integration](ApplicationIntegration.md): там описані locks,
snapshots, slots і application validation. Бібліотека не створює task або
mutex за вас і не робить атомарним читання багатьох різних getters.

## Контрольний список першої інтеграції

1. Готовий QuickStart збирається вашим compiler і виконується без помилки.
2. Клас пристрою й усі потрібні DTO звичайні C++ типи; callbacks `noexcept`.
3. Getter і setter Field працюють з одним canonical `T`.
4. Objects, names, Model і Workspace backing storage мають
   достатній lifetime; реальний caller перевіряє результати.
5. Native читання, запис і потрібні Commands/Services працюють до додавання
   transport layer.
6. Transport передає повний packet, має bounded buffers і не вважає один
   TCP/UART chunk цілим packet.
7. Після запуску на вашому MCU перевірені application callbacks, tasks,
   stack і transport саме вашої прошивки. Host examples не виконують HAL.

Розв'язання типових помилок: [питання та діагностика](Troubleshooting.md).

## Runtime ID і local tables

**Local tables.** Без Model кожний елемент local table отримує позицію за
порядком оголошення; це native доступ поруч із table:

```cpp
inline constexpr ts::FieldTable localFields{
    ts::field<&Device::read, &Device::write>("Config", device)};

enum class LocalField : unsigned { Config = 0 };
auto value = localFields.read<LocalField::Config>();
const auto changed = localFields.write<0>(Config{240.0f, true});
```

Самі tables мають стабільні адреси: не переносіть їх у container, який
переміщує elements.

**Runtime ID.** ID приходить із пакета або від handle (`config.id`); catalogs
моделі вибирають endpoint і перевіряють ID до виклику:

| У цьому місці коду відомо | Приклад | Для чого |
| --- | --- | --- |
| Runtime ID та exact C++ type | `model.fields().readAs<Config>(runtimeId)` | Runtime selection без wire encoding |
| Runtime ID та numeric source value | `model.fields().writeAs(runtimeId, number)` | Checked numeric conversion до типу Field |
| Runtime ID та конкретна definition | `model.fields().visit(runtimeId, visitor)` | Умовний typed branch з `if constexpr` |

Для Config `writeAs` приймає exact `Config`, а не окремий number. Numeric row
у таблиці стосується numeric Field. `readAs<T>` повертає owning copy навіть
для borrowed getter. Для великого payload використайте handle або encoded
path, якщо копія не потрібна.

Коли runtime ID та exact native Request/Response відомі, Command викликайте
через `model.commands().call(id, request)`, а Service — через
`model.services().call<Reply>(id, request)`. Для операцій без Request аргумент
`request` не потрібний. [Flat runtime API](FlatNative.md) описує статуси,
перевірку сигнатур та borrowed result. `visit` лишається для generic обходу,
а encoded API — для wire payload. Публічного `makeId` і compile-time доступу
за ID немає: compile-time доступ — шлях і handle ([прибрано](APIOverview.md#прибрано)).
