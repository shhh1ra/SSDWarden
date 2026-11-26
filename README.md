# SSDWarden

SSDWarden — компактная автономная C++20/Win32-утилита для Windows/WinPE x64: диагностика SATA/NVMe SSD, линейный тест чтения и аппаратное стирание. Версия 0.3.0 добавляет **Disk Benchmark / Linear Read без буквы диска**. По запросу пользователя с 2026-10-16 новая конфигурация по умолчанию собирается в рабочем режиме с аппаратным erase; Safe/Test включается явно. Аппаратная валидация erase остаётся открытым этапом.

Текущая версия **0.3.2**:
- добавляет сквозной диагностический лог по нажатию кнопки стирания (от клика и диалога подтверждения до карты томов/разделов, всех IOCTL/регистров ATA/NVMe и проверки завершения, без записи паролей и пользовательских секторов);
- переводит неподдерживаемые накопители (USB, HDD, съёмные диски, RAID, виртуальные диски) в режим **Read-only**: с них можно безопасно запускать **Disk test / Linear Read** и смотреть доступные метаданные, но аппаратное стирание для них жёстко заблокировано.

Версия **0.3.1** исправляла сопоставление томов в WinPE при неподдерживаемом запросе extents и добавила точную диагностику отказов. Наличие офлайн-Ubuntu/EFI само по себе не является запретом erase из WinPE. Подробнее: [`docs/WINPE_VOLUME_MAPPING.md`](docs/WINPE_VOLUME_MAPPING.md).

Полное техническое задание находится в [`SSD_TOOL_SPEC.md`](SSD_TOOL_SPEC.md). Состояние реализации, границы безопасности и следующий безопасный шаг разработки описаны в [`DEVELOPMENT.md`](DEVELOPMENT.md).
Визуальное обновление от 2026-10-16: карточки дисков/состояния, крупный шрифт, читаемый отчёт и обновлённое окно графика. Предпросмотр на вымышленных дисках и план ручной проверки: [`docs/UI_REFRESH.md`](docs/UI_REFRESH.md).
Низкоуровневые решения по чтению протоколов зафиксированы в [`docs/PROTOCOL_NOTES.md`](docs/PROTOCOL_NOTES.md), а план smoke-тестирования в виртуальной машине — в [`docs/VMWARE_TEST_PLAN.md`](docs/VMWARE_TEST_PLAN.md).

## Текущие границы безопасности

Основной сценарий erase — полностью аппаратно очистить SSD перед повторным использованием и, если это позволяет его прошивка, восстановить просевшую производительность. По умолчанию предпочтителен Block Erase, затем ATA Security Erase / NVMe Format User Data Erase; Crypto Erase остаётся ручным выбором. Успешная очистка сама по себе не означает, что скорость восстановилась или износ уменьшился.

- По умолчанию `SSDW_ENABLE_ERASE=ON`: аппаратный erase доступен после явного подтверждения. Для Safe/Test используйте `-DSSDW_ENABLE_ERASE=OFF`; в таком EXE путь отправки разрушающих команд не компилируется.
- В erase-сборке реализованы ATA Sanitize (block/crypto/overwrite), ATA Secure Erase и Enhanced Secure Erase, NVMe Sanitize (block/crypto/overwrite) и WinPE NVMe Format User Data Erase.
- Операция требует выбора диска/метода, ввода `ERASE`, повторной сверки идентичности, защиты системного диска и блокировки томов. Для ATA Security Erase нужен сохранённый пароль восстановления.
- Неподдерживаемые, неоднозначно определённые, съёмные, USB-, HDD-, RAID- и виртуальные устройства никогда не помечаются как доступные для стирания, но при наличии дескриптора и ненулевой ёмкости доступны в режиме только чтения (**Linear Read**).
- Приложение не содержит кода для HTTP, обновлений, загрузок или веб-скрейпинга.

Сценарий ориентирован на [Parted Magic Secure Erase](https://partedmagic.com/secure-erase/), с адаптацией к Windows API. Порядок работы, ограничения и восстановление ATA описаны в [docs/HARDWARE_ERASE.md](docs/HARDWARE_ERASE.md). База TBW пока пуста; ресурс показывается как `Unknown`.

## Требования для сборки

В главном окне выберите физический SSD → **DISK TEST / LINEAR READ** → размер блока → **Start**. Тест читает весь диск, включая неразмеченную область, через `PhysicalDrive`, показывает график скорости, Current/Min/Max/Avg и прогресс; **Stop** останавливает чтение. Доступен в Safe/Test Mode, не пишет на накопитель и не сохраняет прочитанное содержимое. Подробнее: [docs/LINEAR_READ.md](docs/LINEAR_READ.md).

- Windows 10 или 11 x64
- Visual Studio 2022 Build Tools с компонентом Desktop C++
- Windows 10/11 SDK
- CMake 3.24 или новее

Сборка из командной строки x64 Native Tools:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Явное включение рабочего режима, в том числе для ранее созданного CMake cache:

```powershell
cmake -S . -B build-erase -A x64 -DSSDW_ENABLE_ERASE=ON
cmake --build build-erase --config Release
ctest --test-dir build-erase -C Release --output-on-failure
```

Её EXE: `build-erase/Release/SSDWarden.exe`. Не используйте erase-сборку на ценных данных до аппаратной валидации. NVMe Format требует WinPE; NVMe Sanitize pass-through — Windows 11 или WinPE. Неизвестная/shared/multi-namespace конфигурация блокируется, а отказ контроллера не запускает другой метод.

Переносимый ZIP создаётся скриптом `tools/package-portable.ps1 -BuildDirectory build-portable` после сборки рабочего EXE. Результат — `dist/SSDWarden-0.3.2-win64.zip` и SHA256 рядом. Распакуйте папку целиком и запустите EXE; установка не требуется. Инструкция: [`docs/PORTABLE.md`](docs/PORTABLE.md). Старые каталоги сборки сохраняют прежнее значение `SSDW_ENABLE_ERASE` в cache.

Исполняемый файл будет создан по пути `build/Release/SSDWarden.exe`. Через manifest он запрашивает повышение прав до администратора. Локальная база ресурса накопителей копируется рядом с программой в `data/endurance.db`.

Для дополнительной проверки компиляции и тестов из Ubuntu WSL с MinGW-w64:

```bash
cmake -S . -B build-mingw -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x64.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
```

В WSL Windows test EXE запускаются с Windows-хоста: `ssdw_tests.exe`, `ssdw_erase_policy_tests.exe`, `ssdw_erase_workflow_tests.exe`, `ssdw_safe_mode_tests.exe`, `ssdw_linear_read_tests.exe`, `ssdw_read_io_tests.exe`, `ssdw_storage_descriptor_tests.exe`, `ssdw_volume_mapping_tests.exe`. Erase workflow-тесты используют подставные устройства; тесты чтения — подставной reader и специально созданный временный файл; разбор storage descriptor и карты томов проверяется на синтетических ответах. Физические накопители не открываются. Для MinGW erase-сборки используйте отдельный каталог `build-erase` и параметр `-DSSDW_ENABLE_ERASE=ON`.

MinGW подходит для проверки компиляции и создания Windows x64 executable. Финальный релиз всё равно необходимо пересобрать с MSVC/Windows SDK и проверить в Windows/WinPE, поскольку набор storage-заголовков и поведение драйверов могут отличаться.

Сборка также создаёт `ssdw_controller_probe.exe` — консольный диагностический инструмент для разработчика. Запустите его из терминала с правами администратора, чтобы проверить тот же read-only backend контроллеров и получить краткий отчёт. Пути отправки команд стирания в probe нет.

```powershell
.\build-mingw\ssdw_controller_probe.exe
```

Probe показывает состояние ATA Security (`enabled`, `locked`, `frozen`, счётчик попыток), область действия NVMe Format/namespace и Sanitize Status Log, если контроллер заявляет поддержку Sanitize. Если Windows не предоставляет права администратора, probe завершается до открытия физического диска.

## Инструменты базы ресурса

Во время работы приложение только читает сформированную локальную базу и никогда не обращается к сети.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/endurance-db/validate-db.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/endurance-db/build-db.ps1
```

В `tools/endurance-db/sources/models.json` допускаются только значения, подтверждённые указанным источником производителя. Пустая база считается корректной: интерфейс покажет `Unknown`, а не будет угадывать ресурс накопителя.
