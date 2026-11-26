# SSD Tool — техническое задание для агента

## 1. Цель проекта

Нужно написать небольшую специализированную Windows/WinPE-утилиту для:

- определения SATA SSD и NVMe SSD;
- чтения их состояния;
- отображения SMART / Health-информации;
- определения реально поддерживаемых аппаратных методов очистки;
- безопасного выполнения аппаратного erase/sanitize;
- отображения заявленного производителем ресурса в TBW из локальной офлайн-базы.

Уточнение пользователя от 2026-10-15: основной сценарий erase — полная аппаратная очистка SSD перед повторным использованием, с возможным восстановлением просевшей производительности, как в его практике применения Parted Magic Erase. Рекомендация предпочитает Block Erase, затем ATA Enhanced/Standard Security Erase либо NVMe Format User Data Erase (SES=1, WinPE); аппаратный Sanitize Overwrite — следующий не-криптографический вариант. Crypto Erase требует ручного выбора. Успех команды не является гарантией роста скорости, сброса FTL или восстановления износа. Актуальная политика и ограничения описаны в `docs/HARDWARE_ERASE.md`; приведённые ниже исходные примеры приоритета методов следует читать с учётом этого уточнения.

По визуальной логике ориентироваться скорее на **Hard Disk Sentinel**: компактный интерфейс, список накопителей слева, состояние выбранного накопителя справа.

Уточнение пользователя от 2026-10-16: после Health в сводке показывать записанные ТБ, отработанные дни (часы / 24) и ошибки, сообщаемые контроллером, с точным указанием источника. Отдельно запрошены рабочий режим по умолчанию (`SSDW_ENABLE_ERASE=ON`) и переносимый ZIP; Safe/Test остаётся явной OFF-сборкой. Выбор физического диска, ввод ERASE и остальные runtime-проверки обязательны. Упаковка не означает разрешения запускать erase на подключённых накопителях.

Не делать перегруженный интерфейс уровня Victoria.

Утилита должна быть максимально простой и узкой по назначению.

---

# 2. Жёсткий scope проекта

Поддерживаются **только**:

```text
SATA SSD
NVMe SSD
```

Всё остальное **не поддерживается и поддерживаться не будет**.

Не нужно:

```text
SATA HDD
SAS
SCSI
USB storage
USB-SATA bridges
USB-NVMe bridges
USB flash drives
RAID
Storage Spaces
eMMC
UFS
сетевые диски
```

Не проектировать архитектуру «на будущее» под эти устройства.

Не делать:

```cpp
ScsiDevice
SasDevice
UsbDevice
IStorageProtocol
ISanitizeProvider
generic backend registry
universal storage framework
```

Архитектура должна быть рассчитана исключительно на:

```text
SATA SSD -> ATA backend
NVMe SSD -> NVMe backend
```

Если устройство не является SATA SSD или NVMe SSD:

```text
Unsupported device
```

и никакие destructive-команды ему не отправляются.

---

# 3. Целевая платформа

Программа должна:

- работать как обычный `.exe`;
- требовать административные права;
- нормально запускаться в Windows 10/11;
- в дальнейшем работать в WinPE x64;
- иметь минимальное количество внешних зависимостей.

Предпочтительно:

```text
C++ / Win32 / x64
```

Не делать зависимость от:

```text
PowerShell
.NET Desktop Runtime
WPF
сторонних сервисов
```

если без этого можно обойтись.

---

# 4. Общая логика программы

При запуске:

```text
enumerate physical drives
         |
         v
определить тип устройства
         |
         v
+----------------------+
| SATA SSD             |
| NVMe SSD             |
+----------------------+
         |
         v
прочитать идентификацию
         |
         v
прочитать состояние
         |
         v
определить erase capabilities
         |
         v
найти модель в локальной TBW DB
         |
         v
выбрать рекомендуемый erase method
         |
         v
показать всё пользователю
```

Работать именно с физическими накопителями:

```text
\\.\PhysicalDrive0
\\.\PhysicalDrive1
...
```

---

# 5. Интерфейс

Главное окно должно быть простым.

Слева список физических дисков:

```text
Physical disks

Disk 0
TEAM T253240GB
SATA SSD
240 GB
GOOD

Disk 1
Samsung PM9A1
NVMe SSD
1 TB
GOOD
```

Справа информация по выбранному диску.

Пример SATA SSD:

```text
TEAM T253240GB

Interface:       SATA
Capacity:        240 GB
Firmware:        W0406A0
Serial:          ...
Temperature:     32 C
Power-on hours:  ...
Health:          GOOD

Lifetime / Wear:
92% remaining

Host writes:
17.6 TB

Manufacturer endurance:
120 TBW

Rated endurance used:
14.7%

Errors:
0
```

Ниже отдельный блок erase:

```text
Hardware erase

ATA Sanitize Block Erase       Supported
ATA Crypto Scramble            Unsupported
ATA Sanitize Overwrite         Unsupported
ATA Secure Erase               Supported
Enhanced Secure Erase          Supported

Recommended:
ATA Sanitize Block Erase

[ ERASE SSD ]
```

Для NVMe:

```text
Samsung PM9A1 1TB

Interface:       NVMe
Capacity:        1 TB
Firmware:        ...
Serial:          ...
Temperature:     38 C
Power-on hours:  ...
Health:          GOOD

Percentage Used:
4%

Media Errors:
0

Manufacturer endurance:
600 TBW

Host writes:
58.2 TB

Rated endurance used:
9.7%

Hardware erase

NVMe Sanitize Block Erase      Supported
NVMe Sanitize Crypto Erase     Supported
NVMe Sanitize Overwrite        Unsupported
NVMe Format Secure Erase       Supported

Recommended:
NVMe Sanitize Block Erase

[ ERASE SSD ]
```

Не нужны:

```text
анимации
графики ради графиков
сложные вкладки
темизация
скины
background monitoring
tray
уведомления
```

---

# 6. Обнаружение дисков

Через Windows Storage API определить:

```text
PhysicalDrive number
model
serial
firmware
capacity
bus/interface type
removable / fixed
SSD / HDD
```

Нужно надёжно отличать SATA SSD от SATA HDD.

Нельзя определять поддержку функций по:

```text
модели
названию производителя
строке "SSD"
заранее заданной базе устройств
```

Erase capabilities должны определяться по реальным capability данным устройства.

---

# 7. SATA SSD backend

Реализовать настоящий ATA backend.

Использовать:

```text
CreateFile
DeviceIoControl
ATA pass-through
Windows storage IOCTL
```

Получать:

```text
ATA IDENTIFY DEVICE
```

Из IDENTIFY разобрать как минимум:

```text
Model
Serial
Firmware
Capacity
Rotation rate / SSD detection
SMART support
Security Feature Set
Secure Erase support
Enhanced Secure Erase support
Sanitize Device support
Block Erase support
Crypto Scramble support
Overwrite support
```

Нельзя делать логику вида:

```cpp
if (isSSD)
    supportsSanitize = true;
```

Все capabilities должны следовать из ответа накопителя.

---

# 8. SATA SMART / состояние

Реализовать чтение SMART.

Минимально отображать:

```text
SMART overall state
Temperature
Power-On Hours
Power Cycle Count
Reallocated sectors / blocks
Uncorrectable errors
Wear / Remaining Life
Host Writes
```

Учесть, что vendor-specific SMART attributes отличаются у разных производителей.

Не интерпретировать каждый SMART ID как универсальный.

Неизвестные атрибуты можно показывать отдельной таблицей:

```text
ID | Current | Worst | Threshold | Raw
```

Если lifetime / host writes нельзя корректно определить для конкретного SSD:

```text
Unknown
```

Лучше `Unknown`, чем выдуманное значение.

---

# 9. SATA hardware erase

Поддерживать только реально заявленные устройством методы:

```text
ATA SANITIZE BLOCK ERASE
ATA SANITIZE CRYPTO SCRAMBLE
ATA SANITIZE OVERWRITE
ATA SECURITY ERASE UNIT
ATA ENHANCED SECURITY ERASE
```

Пример порядка выбора:

```text
ATA Sanitize Block Erase
        |
        v
ATA Sanitize Crypto Scramble
        |
        v
ATA Enhanced Secure Erase
        |
        v
ATA Secure Erase
```

Перед реализацией destructive-команд обязательно сверить:

- capability bits;
- command opcode;
- command arguments;
- status/error bits;
- требования ATA ACS;
- поведение Windows ATA pass-through.

Не использовать непроверенные magic values.

Если диск поддерживает команду, но storage controller её не пропускает, не считать операцию успешной.

Выводить понятную ошибку:

```text
The drive reports this erase method as supported,
but the command could not be passed through
the current storage controller.
```

---

# 10. NVMe backend

Использовать Windows NVMe / Storage Protocol API.

Получать:

```text
Identify Controller
Identify Namespace
SMART / Health Information Log
```

через соответствующие Windows storage protocol IOCTL.

Не использовать строковые эвристики по модели устройства для определения capabilities.

---

# 11. NVMe Health

Отображать как минимум:

```text
Model
Serial
Firmware
Capacity
Temperature
Critical Warning
Available Spare
Available Spare Threshold
Percentage Used
Data Units Read
Data Units Written
Host Read Commands
Host Write Commands
Controller Busy Time
Power Cycles
Power-On Hours
Unsafe Shutdowns
Media and Data Integrity Errors
Error Information Log Entries
```

---

# 12. NVMe erase capabilities

Определять реальные возможности контроллера:

```text
Sanitize supported
Block Erase supported
Crypto Erase supported
Overwrite supported
Format NVM support
Secure Erase Settings support
```

Поддержать:

```text
NVMe Sanitize Block Erase
NVMe Sanitize Crypto Erase
NVMe Sanitize Overwrite
NVMe Format NVM Secure Erase
```

Пример приоритета:

```text
NVMe Sanitize Block Erase
        |
        v
NVMe Sanitize Crypto Erase
        |
        v
NVMe Format NVM Secure Erase
```

Не запускать неподдерживаемую операцию.

---

# 13. TRIM не нужен

В коде и UI не путать:

```text
TRIM / Deallocate
```

с:

```text
Sanitize
Secure Erase
Format Secure Erase
```

TRIM в рамках этого проекта вообще не нужен.

Пользовательская кнопка:

```text
ERASE SSD
```

или:

```text
SANITIZE / ERASE
```

Внутри проекта это аппаратная очистка SSD, а не файловый TRIM.

---

# 14. Никакого software overwrite fallback

Не делать скрытый fallback:

```text
write zeroes over whole disk
```

Если подходящего аппаратного erase-метода нет:

```text
No supported hardware erase method found.
```

Всё.

Не использовать:

```text
dd-like overwrite
filesystem format
partition deletion
TRIM as erase substitute
```

---

# 15. Защита от случайного уничтожения данных

Destructive-команды нельзя выполнять мгновенно.

После нажатия:

```text
ERASE SSD
```

показать:

```text
Samsung SSD 870 EVO
PhysicalDrive2
500 GB
Serial: S6P...

Selected operation:
ATA Sanitize Block Erase

ALL DATA ON THIS DRIVE WILL BE LOST.
```

Для подтверждения потребовать ввод:

```text
ERASE
```

Перед выполнением заново открыть устройство и сверить:

```text
PhysicalDrive number
model
serial
capacity
```

Это необходимо, чтобы не стереть другой накопитель, если между enumeration и выполнением изменилась конфигурация устройств.

---

# 16. Защита системного диска

Если приложение запущено в обычной Windows, а выбранный SSD содержит текущую Windows / boot / system volume:

```text
Erase blocked:
this drive contains the currently running Windows installation.
```

Destructive operation должна быть заблокирована.

В WinPE для offline-дисков блокировки быть не должно.

---

# 17. Progress / status

Если стандарт позволяет получить реальный прогресс:

```text
Sanitizing...
37%
```

Если реальный процент получить нельзя:

```text
Sanitizing...
Operation in progress
```

Нельзя рассчитывать fake percentage исходя из:

```text
elapsed time
estimated duration
disk capacity
```

После завершения обязательно повторно запросить состояние устройства.

Сообщение:

```text
Erase completed successfully.
```

выводить только после подтверждённого успешного завершения команды.

---

# 18. Ошибки

Программа не должна падать при проблемах с устройством.

Обрабатывать:

```text
Access denied
Device not found
Device disappeared
Command rejected
Unsupported command
Controller blocked pass-through
Command timeout
Device busy
Sanitize already in progress
Invalid response
Malformed IDENTIFY data
```

Ошибки должны быть понятны пользователю и попадать в лог.

---

# 19. Логи

Сделать простой текстовый лог:

```text
logs\
  2026-10-01_001532.log
```

Пример:

```text
PhysicalDrive: 2
Model: TEAM T253240GB
Serial: ...
Protocol: ATA

ATA IDENTIFY: OK
SMART READ DATA: OK

Sanitize Block Erase: supported
Sanitize Crypto Scramble: unsupported
Secure Erase: supported

TBW database match:
ExactModel

Manufacturer endurance:
120 TBW

Selected method:
ATA SANITIZE BLOCK ERASE

Command submitted: OK
Operation status: in progress
Operation completed: OK
```

Не читать и не логировать пользовательские данные с накопителя.

Только:

```text
device metadata
health
capabilities
database match
commands
results
errors
```

---

# 20. Локальная база TBW / endurance

## 20.1. Цель

Программа должна уметь офлайн показывать заявленный производителем ресурс конкретного SSD:

```text
Manufacturer rated endurance:
120 TBW
```

Основная программа **никогда не должна обращаться в интернет** для получения этой информации.

Никаких:

```text
HTTP requests
web scraping
online API
manufacturer API
Google/Bing search
automatic downloads
```

во время обычной работы SSD Tool.

---

# 20.2. Что считается правильным источником

Предпочтительные источники:

```text
manufacturer datasheet
manufacturer product page
manufacturer support page
official product specification PDF
```

Сторонние сайты, магазины, агрегаторы и форумы можно использовать только как подсказку для поиска первоисточника.

В итоговой локальной базе желательно хранить именно значение, подтверждённое официальным источником производителя.

---

# 20.3. Главный принцип сопоставления

Не использовать серийный номер как основной ключ.

Основной матчинг строить по:

```text
1. Exact hardware model / SKU / part number + capacity
2. Exact IDENTIFY model string + capacity
3. Known model alias + capacity
4. Family + capacity, только если соответствие однозначное
5. иначе Unknown
```

Serial number допускается только как дополнительный discriminator, если для конкретного производителя формат серийника достоверно известен.

Нельзя делать:

```text
Samsung + 500 GB -> 300 TBW
```

Потому что у одного производителя может быть множество моделей одинаковой ёмкости с разным TBW.

---

# 20.4. Какие данные использовать из устройства

Из ATA IDENTIFY / NVMe Identify нужно сформировать структуру:

```cpp
DeviceIdentity
{
    Vendor
    Model
    HardwareModelOrSku
    Serial
    Firmware
    CapacityBytes
    InterfaceType
}
```

Пример:

```text
Vendor:       Samsung
Model:        Samsung SSD 980 250GB
SKU:          MZ-V8V250BW
Serial:       S64BNJ0T100345L
Capacity:     250 GB
Interface:    NVMe
```

Для матчинга наиболее ценны:

```text
MZ-V8V250BW
Samsung SSD 980 250GB
250 GB
```

Serial использовать только как дополнительный идентификатор.

---

# 20.5. Номинальная ёмкость

Не сравнивать только строку вида:

```text
500 GB
```

База должна учитывать реальные SKU:

```text
120 GB
128 GB
240 GB
250 GB
256 GB
480 GB
500 GB
512 GB
960 GB
1 TB
1.92 TB
...
```

500 GB и 512 GB нельзя автоматически считать одной моделью.

Можно хранить:

```text
nominal_capacity_gb
capacity_min_bytes
capacity_max_bytes
```

чтобы корректно сопоставлять реальный namespace/LBA capacity с маркетинговым SKU.

---

# 20.6. Формат source-of-truth базы

Исходник базы для разработчика должен быть человекочитаемым.

Предпочтительно:

```text
YAML
```

или:

```text
JSON
```

Пример YAML:

```yaml
- vendor: Samsung
  family: "980"
  interface: nvme

  models:
    - "Samsung SSD 980 250GB"
    - "MZ-V8V250BW"

  nominal_capacity_gb: 250

  capacity_bytes:
    min: 249000000000
    max: 251000000000

  endurance:
    tbw: 150

  warranty:
    years: 5

  source:
    type: manufacturer_datasheet
    title: "Samsung SSD 980 Data Sheet"
    url: "https://..."
    checked: "2026-10-01"
```

Для одной линейки можно хранить несколько capacity-вариантов:

```yaml
- vendor: Example
  family: Example SSD

  capacities:
    - capacity_gb: 250
      tbw: 120

    - capacity_gb: 500
      tbw: 240

    - capacity_gb: 1000
      tbw: 480
```

---

# 20.7. Runtime database

Основная программа не обязана напрямую читать большой YAML.

На этапе сборки:

```text
sources/*.yaml
      |
      v
validate_db.py
      |
      v
build_db.py
      |
      v
endurance.db
```

Runtime DB может быть:

```text
SQLite
```

или компактный собственный read-only формат.

SQLite предпочтителен как простой и прозрачный вариант.

Пример таблицы:

```text
ssd_models
+ id
+ vendor
+ family
+ interface
+ exact_model
+ model_alias
+ sku
+ nominal_capacity_gb
+ capacity_min_bytes
+ capacity_max_bytes
+ rated_tbw
+ warranty_years
+ source_type
+ source_title
+ source_url
+ source_checked
+ notes
```

База должна быть локальной и поставляться вместе с приложением либо быть встроена в resources приложения.

---

# 20.8. Отдельный редактор базы

Основная SSD Tool не должна заниматься поиском данных в интернете.

Для пополнения базы можно сделать отдельный dev-tool:

```text
SSDDatabaseEditor.exe
```

или простой внутренний tool/script.

Он может автоматически считывать с подключённого SSD:

```text
Vendor
Model
Hardware Model / SKU
Capacity
Serial
Firmware
Interface
```

и показывать:

```text
Vendor:   Samsung
Model:    Samsung SSD 980 250GB
SKU:      MZ-V8V250BW
Capacity: 250 GB
Serial:   S64BNJ0T100345L
```

---

# 20.9. Генерация поисковых запросов

Редактор базы может автоматически генерировать запросы для ручного поиска спецификации.

Например:

```text
Samsung MZ-V8V250BW 250GB TBW datasheet
Samsung MZ-V8V250BW TBW
Samsung 980 250GB endurance
Samsung MZ-V8V250BW datasheet
```

Пользователь вручную открывает браузер, находит официальный datasheet / product page и вносит:

```text
Rated TBW
Warranty
Source type
Source title
Source URL
Checked date
```

После этого запись добавляется в source-of-truth YAML/JSON.

Основная программа при этом остаётся полностью offline.

---

# 20.10. Что хранить в каждой записи

Минимально:

```text
vendor
family
interface
exact model
SKU / part number
aliases
nominal capacity
rated TBW
source type
source title
source URL
source checked date
```

Опционально:

```text
warranty years
DWPD
notes
product revision
known serial prefix
firmware notes
```

---

# 20.11. Source provenance

Для каждой записи обязательно сохранять источник.

Не просто:

```text
870 EVO 500 GB = 300 TBW
```

а:

```text
Vendor:
Samsung

Family:
870 EVO

SKU:
MZ-77E500

Capacity:
500 GB

Rated endurance:
300 TBW

Source:
Samsung 870 EVO Data Sheet

Source type:
manufacturer_datasheet

Checked:
2026-10-01
```

Это нужно для проверки происхождения значения через месяцы или годы.

---

# 20.12. Confidence матчинга

Ввести явный уровень уверенности:

```cpp
enum class MatchConfidence
{
    ExactModel,
    ModelAlias,
    FamilyCapacity,
    Ambiguous,
    NotFound
};
```

Пример UI:

```text
Manufacturer endurance:
150 TBW

Database match:
Exact model
```

или:

```text
Manufacturer endurance:
Unknown

Database match:
Not found
```

При:

```text
Ambiguous
```

TBW лучше вообще не показывать.

---

# 20.13. Никогда не угадывать TBW

Критическое требование:

**Никогда не вычислять и не угадывать заявленный TBW** на основании:

```text
SMART wear
NVMe Percentage Used
NAND capacity
controller model
flash type
over-provisioning
похожей модели
похожего SKU
manufacturer average
capacity alone
serial alone
```

Rated TBW показывается только при достаточно надёжном совпадении с записью локальной базы.

Если совпадения нет:

```text
Manufacturer endurance:
Unknown
```

---

# 20.14. TBW и SMART wear — разные вещи

Не путать:

```text
Manufacturer rated endurance
```

с:

```text
SMART/NVMe reported wear
```

Программа должна отображать их отдельно.

Пример:

```text
Manufacturer endurance:
120 TBW

Host writes:
17.6 TB

Rated endurance used:
14.7%

SSD reported wear:
8%
```

`Rated endurance used` считать как:

```text
HostWritesTB / RatedTBW * 100
```

только если:

```text
HostWrites известен
RatedTBW известен
```

Если хотя бы одного значения нет:

```text
Unknown
```

---

# 20.15. TBW не означает физическую смерть SSD

В UI использовать формулировку:

```text
Manufacturer rated endurance
```

или:

```text
Rated TBW
```

Не писать:

```text
SSD lifetime = 120 TBW
```

TBW является заявленным производителем endurance rating, а не гарантированной точкой физического отказа накопителя.

---

# 20.16. Архитектура TBW DB

Концептуально:

```text
ATA/NVMe Identify
        |
        v
DeviceIdentity
+ vendor
+ model
+ sku
+ serial
+ firmware
+ capacity
        |
        v
EnduranceDatabase
+ normalize vendor
+ normalize model
+ resolve aliases
+ exact SKU match
+ capacity match
+ optional serial discriminator
        |
        v
EnduranceInfo
+ RatedTBW
+ Warranty
+ Family
+ MatchConfidence
+ Source
```

---

# 21. Архитектура проекта

Не переусложнять.

Пример:

```text
src/
+-- app/
|   +-- Main.cpp
|   +-- MainWindow.cpp
|
+-- common/
|   +-- PhysicalDisk.cpp
|   +-- DiskHealth.cpp
|   +-- EraseCapabilities.cpp
|   +-- DeviceIdentity.cpp
|   +-- WinStorageUtils.cpp
|
+-- ata/
|   +-- AtaDevice.cpp
|   +-- AtaIdentify.cpp
|   +-- AtaSmart.cpp
|   +-- AtaSanitize.cpp
|   +-- AtaSecurityErase.cpp
|
+-- nvme/
|   +-- NvmeDevice.cpp
|   +-- NvmeIdentify.cpp
|   +-- NvmeHealth.cpp
|   +-- NvmeSanitize.cpp
|   +-- NvmeFormat.cpp
|
+-- endurance/
|   +-- EnduranceDatabase.cpp
|   +-- EnduranceMatcher.cpp
|   +-- EnduranceInfo.cpp
|
+-- logging/
    +-- Logger.cpp
```

Dev tools отдельно:

```text
tools/
+-- endurance-db/
    +-- sources/
    |   +-- samsung.yaml
    |   +-- crucial.yaml
    |   +-- kingston.yaml
    |   +-- wd.yaml
    |   +-- team.yaml
    |   +-- ...
    |
    +-- build_db.py
    +-- validate_db.py
```

GUI не должен напрямую:

```text
собирать ATA taskfile
собирать NVMe command
вызывать низкоуровневые destructive IOCTL
делать SQL-запросы по строкам из UI
```

Использовать нормальные структуры данных:

```cpp
PhysicalDisk
DeviceIdentity
DiskHealth
EraseCapabilities
EraseMethod
EraseStatus
EnduranceInfo
```

---

# 22. Safe/Test mode

На первом этапе destructive-команды **не выполнять вообще**.

Реализовать Safe/Test Mode:

```text
enumerate
identify
read health
parse capabilities
query local TBW database
select erase method
build intended operation
log intended operation
```

но физически erase-команду не отправлять.

В логе:

```text
TEST MODE

Would execute:
ATA SANITIZE BLOCK ERASE

Target:
PhysicalDrive2
TEAM T253240GB
Serial: ...
```

Реальное выполнение destructive-команд должно включаться отдельным механизмом, например:

```cpp
EnableDestructiveCommands = false;
```

либо build option:

```text
ENABLE_DESTRUCTIVE_COMMANDS
```

По умолчанию destructive mode выключен.

---

# 23. Этапы разработки

## Этап 1 — read-only MVP

Сначала сделать только:

```text
запуск приложения
enumerate PhysicalDrive
SATA/NVMe detection
ATA IDENTIFY
NVMe Identify
SATA SMART
NVMe Health
capability parsing
GUI
logs
Safe/Test mode
DeviceIdentity
local TBW database read
TBW matching
```

Никаких реальных erase-команд.

После этого показать рабочее состояние приложения.

---

## Этап 2 — TBW database tooling

Сделать:

```text
YAML/JSON source database
validator
SQLite builder
runtime matcher
database editor / helper
search query generator
source provenance
confidence levels
```

Проверить, что:

```text
Exact SKU + capacity -> exact match
Alias + capacity -> alias match
Unknown model -> Unknown
Ambiguous match -> Unknown
```

---

## Этап 3 — destructive backend

Только после того, как read-only часть стабильно работает:

```text
ATA Sanitize
ATA Secure Erase
NVMe Sanitize
NVMe Format Secure Erase
progress polling
completion verification
```

---

# 24. Тестирование

Первичное тестирование провести в VMware.

Там проверить:

```text
application startup
UI
disk enumeration
unsupported devices
permissions
DeviceIoControl errors
capability parser
Safe/Test mode
logs
error handling
TBW DB loading
TBW matching
```

Не считать VMware доказательством корректной работы реального hardware erase.

Настоящие destructive-команды тестировать только на специально выделенных ненужных SSD:

```text
SATA SSD
NVMe SSD
```

Проверить сценарии:

```text
supported command
unsupported command
controller rejection
timeout
device disappearing
sanitize already active
restart / power interruption
successful completion
```

---

# 25. Что не делать

Не добавлять:

```text
benchmarks
read/write speed tests
surface scans
bad block scan
partition manager
filesystem tools
cloning
imaging
recovery
RAID
SAS
HDD support
USB support
flash drive support
TRIM optimization
SMART history
background monitoring
tray
notifications
graphs
automatic firmware updater
automatic driver installation
online SSD database
runtime web scraping
runtime internet access
```

Это не Victoria и не полный Hard Disk Sentinel.

Это узкая утилита:

```text
SATA SSD / NVMe SSD
         |
         v
определить
         |
         v
показать состояние
         |
         v
найти rated TBW в локальной DB
         |
         v
определить hardware erase capabilities
         |
         v
выбрать лучший доступный метод
         |
         v
безопасно выполнить аппаратный erase
```

---

# 26. Главное требование к реализации

Перед написанием destructive части обязательно сверить с актуальной документацией Microsoft и спецификациями ATA/NVMe:

```text
структуры
capability bits
opcodes
command fields
response fields
status polling
completion conditions
error handling
Windows pass-through restrictions
```

Не придумывать поведение устройства.

Не считать отсутствие Windows API error доказательством успешной очистки.

Успех должен подтверждаться состоянием самого накопителя.

Для endurance DB:

- не угадывать TBW;
- не определять TBW только по vendor/capacity;
- не использовать serial как основной ключ;
- хранить официальный источник;
- при неоднозначности показывать `Unknown`;
- основная программа должна оставаться полностью offline.

**Начать с полностью рабочего read-only MVP + Safe/Test Mode + локального TBW matcher. Только после проверки этого этапа переходить к реальным destructive-командам.**
