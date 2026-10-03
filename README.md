# SSDWarden

SSDWarden — компактная автономная утилита для Windows/WinPE x64, предназначенная для диагностики SATA SSD и NVMe SSD. Текущий этап разработки — **read-only MVP** с Safe/Test Mode, включаемым на этапе компиляции.

Полное техническое задание находится в [`SSD_TOOL_SPEC.md`](SSD_TOOL_SPEC.md). Состояние реализации, границы безопасности и следующий безопасный шаг разработки описаны в [`DEVELOPMENT.md`](DEVELOPMENT.md).
Низкоуровневые решения по чтению протоколов зафиксированы в [`docs/PROTOCOL_NOTES.md`](docs/PROTOCOL_NOTES.md), а план smoke-тестирования в виртуальной машине — в [`docs/VMWARE_TEST_PLAN.md`](docs/VMWARE_TEST_PLAN.md).

## Текущие границы безопасности

- В исходном коде отсутствуют разрушающие команды ATA и NVMe.
- Для приложения задано определение `SSDW_SAFE_TEST_MODE=1`.
- Кнопка в разделе стирания только записывает предполагаемую операцию в лог.
- Неподдерживаемые, неоднозначно определённые, съёмные, USB-, HDD-, RAID- и прочие устройства вне установленного scope никогда не помечаются как доступные для стирания.
- Приложение не содержит кода для HTTP, обновлений, загрузок или веб-скрейпинга.

## Требования для сборки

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

Исполняемый файл будет создан по пути `build/Release/SSDWarden.exe`. Через manifest он запрашивает повышение прав до администратора. Локальная база ресурса накопителей копируется рядом с программой в `data/endurance.db`.

Для дополнительной проверки компиляции и тестов из Ubuntu WSL с MinGW-w64:

```bash
cmake -S . -B build-mingw -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x64.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
ctest --test-dir build-mingw --output-on-failure
```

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
