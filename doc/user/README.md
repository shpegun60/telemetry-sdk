# Посібник користувача

[Репозиторій](../../README.md) · [Індекс документів](../README.md) ·
[API шпаргалка](API-CHEATSHEET.md) · [Архітектура](../Architecture.md)

**[API Map: оберіть Native / Encoded / Codec / Resource](APIOverview.md)**
показує потрібні objects, headers, canonical reference та повну програму.

Це вхідна сторінка документації **поточного C++20 API**. Для першої інтеграції
не потрібно читати звіти агентів або весь план реалізації.

**Одна форма всюди — дерево груп, шляхи й handles.** `ts::group(name, items...)`
описує гілку, `Model{branches...}` монтує гілки, а endpoint адресують шляхом
`adc/channel1/Gain` на пристрої, у Static C++ клієнті, у TS/JS і в Dynamic
клієнті: [одна операція в чотирьох місцях](APIOverview.md#одна-операція-в-чотирьох-місцях),
[приклад із файлів гілок](../../examples/group_tree/README.md). Клієнт без SDK
читає Field за [покроковим прикладом із байтами](ReadingAFieldByHand.md).
Плоскі каталоги та публічний `makeId` [прибрано](APIOverview.md#прибрано).

Якщо ви пишете клієнт, а не firmware Model, оберіть
[типізований DeviceClient](../AsyncClient.md) або
[DynamicClient для runtime-схеми](../DynamicClientUsage.md).
Для готового вікна починайте з [Qt/QML Inspector](https://github.com/shpegun60/telemetry-ux/blob/main/examples/inspector/README.md),
а для вибору build-проєкту — з [індексу прикладів](../../examples/README.md).
Маршрут нижче присвячений інтеграції Model у власний застосунок.

Потрібно швидко згадати назви викликів — відкрийте
[односторінкову API шпаргалку](API-CHEATSHEET.md).

## Навігація

- [Маршрут від першого запуску до своєї прошивки](#маршрут-від-першого-запуску-до-своєї-прошивки)
- [Окремі API за сімейством](#окремі-api-за-сімейством)
- [Довідник за завданням](#довідник-за-завданням)
- [Три незалежні способи користування](#три-незалежні-способи-користування)
- [Правила, які потрібно пам'ятати](#правила-які-потрібно-памятати)

## Маршрут від першого запуску до своєї прошивки

| Порядок | Практичний розділ | Що буде готове після нього |
| --- | --- | --- |
| 1 | [Перша інтеграція](GettingStarted.md) | Build settings, свій клас, група Model, handles і шляхи |
| 2 | [Application integration](ApplicationIntegration.md) | Прикладні правила, lifetime, bindings/slots, task synchronization та status handling |
| 3 | [Transport walkthrough](TransportWalkthrough.md) | Повний receive → framing → telemetry/resource operation → reply шлях |
| 4 | [Device integration example](../../examples/device_integration/README.md) | Готовий проєкт із кількох файлів, CMake та host перевірками |
| 5 | [Питання та діагностика](Troubleshooting.md) | Рішення типових build, signature, ID, Workspace і transport проблем |

`NativeApi` нижче — reference native викликів. Для першої інтеграції
почніть з кроку 1; повні declarations і callbacks є у runnable programs.

## Окремі API за сімейством

| Розділ | Що пояснює | Наступний крок |
| --- | --- | --- |
| [Model: дерево груп](Model.md#group-tree-модель-із-файлів-гілок) | Групи з файлів гілок, шлях `group/.../endpoint`, named handles, імена типів | [group_tree](../../examples/group_tree/README.md) |
| [Fields](Fields.md) | Getter/setter forms, exact/As доступ, owning/borrowed results і callbacks | [Tables and catalogs](TablesAndCatalogs.md) |
| [Using only what you need](UsingOnlyWhatYouNeed.md) | The codec, a Service or the dispatch alone, beside the application's own code and transport | [YourOwnParts.cpp](../../examples/user_guide/YourOwnParts.cpp) |
| [Value limits](ValueLimits.md) | Ranges, units and defaults of values in the descriptor: for a struct's members and for a Field, read in C++, JS and Python | [tests/value_limits](../../tests/value_limits/README.md) |
| [Serving Modbus from the Model](ModbusServer.md) | A Modbus map declared beside the Model, served to SCADA and PLC masters over Modbus TCP and published as `/telemetry/modbus.bin` | [tests/modbus_server](../../tests/modbus_server/README.md) |
| [Fields bound to variables](FieldsBoundToVariables.md) | Field прямо на змінній: read-only за constness, check і notification, live або snapshot під guard | [tests/field_variables](../../tests/field_variables/README.md) |
| [Runtime native API та обхід](Ergonomics.md) | callRaw, readBorrowed, readAsResult, flat traversal і caller buffer maxima | [Runnable example](../../examples/user_guide/Ergonomics.cpp) |
| [Command/Service: один runtime result](FlatNative.md) | call, call<Reply>, callBorrowed<Reply>, один status/value і exact ownership | [Runnable example](../../examples/user_guide/FlatNative.cpp) |
| [Commands](Commands.md) | Дії без response payload, Request, Executed/Accepted/refusal і повтори | [Tables and catalogs](TablesAndCatalogs.md) |
| [Services](Services.md) | Request/Response, status, owning/borrowed результат і encoded reply | [Tables and catalogs](TablesAndCatalogs.md) |
| [Tables and catalogs](TablesAndCatalogs.md) | Internal catalog engine під деревом: local Position, global PackedId, typed traversal і runtime indexes | [Model](Model.md) |
| [Model](Model.md) | Спільний structural registry, ModelView, TypeIds і encoded access | [Codec and Workspace](CodecAndWorkspace.md) |
| [Codec and Workspace](CodecAndWorkspace.md) | Canonical bytes, Lease lifetime, storage budget, scratch і overlap | [Descriptor and Values](DescriptorAndValues.md) |
| [Resource files](Resources.md) | Provider signatures, FileSystem/FileView, cursor, partial transfer і capability | [Descriptor and Values](DescriptorAndValues.md) |
| [Descriptor and Values](DescriptorAndValues.md) | Model metadata, live Fields, fingerprint, buffers і token boundaries | [Wire v3.1](../WireV3.md) |
| [Reading a Field without the SDK](ReadingAFieldByHand.md) | Один FieldRead через TCP байт за байтом: файли, descriptor, ID `1:0`, session, request і reply | [Request and reply frames](../WireV3.md#request-and-reply-frames-teq1-v1) |
| [Resource packet protocol](../../lib/resource/protocol/README.md) | Exact LIST/STAT/READ/WRITE/SAVE envelopes і errors | [Transport walkthrough](TransportWalkthrough.md) |
| [COBS integration](COBSIntegration.md) | Real `cobs::Endpoint`, pending TX ownership і повний resource round trip | [COBS example](../../examples/cobs_integration/README.md) |
| [Native reference](NativeApi.md) | Native calls, bindings, slots, conversions, traversal і lifetime | [API Map](APIOverview.md) |

Окремі сторінки мають API tables, значення результатів і lifetime.
Зразки statements позначені як fragments; готові translation units та
project sources наведені у [прикладах](../../examples/user_guide/README.md).

## Довідник за завданням

| Завдання | Де читати | Повна програма |
| --- | --- | --- |
| Модель із файлів гілок, шляхи, named handles, імена типів | [Model: group tree](Model.md#group-tree-модель-із-файлів-гілок), [Fields: імена типів](Fields.md#8-імена-типів-у-descriptor) | [group_tree](../../examples/group_tree/main.cpp), [QuickStart.cpp](../../examples/user_guide/QuickStart.cpp) |
| Ту саму операцію на пристрої, у Static C++, TS/JS і Dynamic клієнті | [API Map](APIOverview.md#одна-операція-в-чотирьох-місцях) | [client_handles](../../tests/client_handles/README.md) |
| Прочитати Field без SDK, будь-якою мовою | [Reading a Field without the SDK](ReadingAFieldByHand.md), [WireV3](../WireV3.md) | [field_by_hand](../../tests/field_by_hand/README.md) |
| Перші native calls без Model/Workspace | [Native API](NativeApi.md) | [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) |
| Самостійно перетворити struct/array ↔ bytes | [Codec and Workspace](CodecAndWorkspace.md) | [Codec.cpp](../../examples/user_guide/Codec.cpp) |
| Оголосити Field, Command, Service; працювати з native типами | [Fields](Fields.md), [Commands](Commands.md), [Services](Services.md) | [Native.cpp](../../examples/user_guide/Native.cpp) |
| Локальні/глобальні ID, iteration і indexes (internal engine) | [Tables and catalogs](TablesAndCatalogs.md) | [Native.cpp](../../examples/user_guide/Native.cpp) |
| Model, TypeRegistry, runtime view та encoded buffers | [Model](Model.md), [Codec and Workspace](CodecAndWorkspace.md) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) |
| Оголосити масив файлів і власний provider, вибрати шляхи | [Resource files](Resources.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| LIST/STAT/READ/WRITE/SAVE, порційний transfer і cursor | [Resource files](Resources.md), [protocol](../../lib/resource/protocol/README.md) | [Resources.cpp](../../examples/user_guide/Resources.cpp) |
| Прийняти UART/TCP frame і звернутися до Model без файлів | [Транспорт і ресурси](TransportAndResources.md) | [Encoded.cpp](../../examples/user_guide/Encoded.cpp) |
| Descriptor/Values та browser decoding | [Descriptor and Values](DescriptorAndValues.md) | [Клієнти](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md) |
| Узгодити descriptor один раз на з'єднання | [Bind/Exchange example](../../examples/structured_protocol/README.md) | [Транспорт і ресурси](TransportAndResources.md) |
| Типізовано викликати віддалений endpoint | [RpcClient](../RpcClientV1.md) | [Typed client](../../examples/rpc_client/README.md) |
| Обслуговувати кілька незалежних RPC-сеансів | [RpcSessionPool](../RpcSessionsV1.md) | [Multi-session setup](../../examples/rpc_multi_session/README.md) |
| Передати resource packets через чинний COBS endpoint | [COBS integration](COBSIntegration.md) | [Cobs example](../../examples/cobs_integration/README.md) |
| Зібрати й виконати приклади | [Приклади посібника](../../examples/user_guide/README.md) | [Runner](../../tests/docs/README.md) |

## Три незалежні способи користування

До Native, Encoded і Resource додається **самостійний Codec**. Він працює
без endpoints. Старий заголовок залишено для сумісності посилань; усі чотири
маршрути тепер зведено в [API Map](APIOverview.md).

```mermaid
flowchart TD
    A[Application C++ objects] --> B[ts::group branches]
    B --> M[Model + structural registry]
    M --> D[Native calls by path or handle]
    M --> V[ModelView + compiled adapter]
    V --> E
    M --> F[Descriptor / Values providers]
    G[Custom file providers] --> H[Flat FileSystem]
    F --> H
    H --> I[resource::protocol::process]
    J[Application UART / TCP framing] --> E
    J --> I
    X[Supported C++ DTO] --> Y[Standalone Codec]
    Y --> Z[Canonical bytes]
```

**Локальна бізнес-логіка:** викликайте handles і функції шляху
(`config.read()`, `ts::read<model, "device/Config">()`). Файли, протокол і
Workspace для звичайних typed викликів не потрібні.

**Власний транспорт без файлів:** після складання повного frame розберіть
операцію/ID та передайте payload у ModelView adapter. Endpoint виконує callback;
ваш transport відповідає за framing, connection state і delivery.

**Самостійний Codec:** передайте object і byte span у `encode`/`decode`.
Workspace потрібний лише для форми decode, яка створює object у caller scratch.
Реальні сигнатури й lifetime є у [Codec довіднику](CodecAndWorkspace.md).

**Файловий інтерфейс:** додайте providers до `resource::filesystem(...)` і
передайте повний packet у `resource::protocol::process(...)`. Provider може
віддавати bytes з Flash/RAM, генерувати їх або звертатися до storage.

## Правила, які потрібно пам'ятати

- Назви й borrowed objects живуть довше за Model. Slots дозволяють
  перев'язати target, але не керують зовнішньою синхронізацією.
- Endpoint адресують шляхом `group/.../endpoint`. Його ID на wire — packed
  u32 із позицій групи та entry; це позиція в одному descriptor, тож клієнт
  зберігає ID разом із fingerprint. Runtime lookup індексує масиви.
- Field повертає `T` або `const T&`. Setter повертає `WriteResult`; Command —
  `CommandResult`. Callback має бути `noexcept`.
- Діапазон, unit і default Field чи члена структури описують опції
  `.range()`, `.unit()`, `.defaultValue()` і `TypeReflection<T>::limits`
  ([Value limits](ValueLimits.md)). У descriptor вони лише підказка клієнту:
  nothing on the device checks a value against them. A setter, or `.check()`
  on a Field bound to a variable, refuses a value; a variable Field with no
  check stores a value outside its range. Persistence реалізує застосунок.
- Local storage budget 32 B задається при компіляції; більші encoded об'єкти
  використовують caller-owned Workspace. Budget не змінює wire semantics.
- UART/TCP callback може отримати лише частину packet або кілька packets
  одразу. Збирайте frame до виклику library processor.

API reference доступний у [telemetry](../../lib/telemetry/README.md),
[resource](../../lib/resource/README.md) і [slot](../../lib/telemetry/slot/README.md).
Інженерні рішення та історичні вимірювання мають окремий
[індекс документів](../README.md).
