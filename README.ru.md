# AppIsolation

**Бесплатная система мониторинга и будущей изоляции приложений для Windows 11.**

AppIsolation развивается как одна единая бесплатная версия для всех пользователей. Платных редакций, подписок, рекламы, аккаунтов и обязательной облачной инфраструктуры не планируется.

## Разработка

Проект создаётся при помощи **ChatGPT (OpenAI)**. Основной язык приложения, интерфейса и логики правил — **Blood**. Небольшой слой **C / Win32** используется для прямого вызова тех API Windows, которые необходимы приложению.

> **Статус: 0.3.2-dev. Это пока не средство защиты.** Программа собирает ограниченный read-only снимок процессов, показывает установленные IPv4 TCP-соединения, позволяет проверять путь, SHA-256 и Authenticode-подпись выбранного исполняемого файла. Раздел Rules формирует только предварительные решения. AppIsolation пока не изолирует, не блокирует и не изменяет работу приложений. Не полагайтесь на неё для защиты компьютера.

## Что уже реализовано

- Графический интерфейс Blood: Overview, Applications, Activity, Rules и About.
- Снимок процессов через Toolhelp32: PID, родительский PID, число потоков, приоритет и имя EXE. Максимум 512 строк, ручное обновление. Отдельно добавлен opt-in worker, который сравнивает полные снимки каждые 1000 мс по умолчанию (допустимо 500–60000 мс); он не является real-time источником и может пропустить процесс, запустившийся и завершившийся между опросами.
- Process Inspector: полный путь и время создания процесса через PROCESS_QUERY_LIMITED_INFORMATION.
- Проверка файла по запросу: SHA-256 через Windows CNG и Authenticode через WinTrust на том же открытом файловом дескрипторе.
- Дополнительные сведения о сертификате: издатель, издатель сертификата, SHA-256 отпечаток и время подписи, когда WinTrust предоставляет такие данные. Эти сведения могут быть неполными.
- Подсчёт установленных IPv4 TCP-соединений по PID через IP Helper. Это отдельный снимок, который не является атомарным со снимком процессов.
- Activity: матрица источников отдельно показывает ручные снимки процессов/сети, отдельный Toolhelp polling worker, экспериментальный WMI-источник и неподключённые ETW, файловый и реестровый источники. Toolhelp запускается только вручную, использует отдельную сессию `PROCESS_SNAPSHOT`, ограниченную очередь и собственную ленту предполагаемых изменений; метрики выборок и потерь отображаются отдельно. Очередь читается пакетами до 256 записей при Refresh. Пока worker работает или ожидает очистки, ручные дельты подавляются, чтобы не дублировать события. WMI остаётся отдельным источником. WMI использует время события провайдера, помечает атрибуцию как best-effort и не получает время создания процесса или имя исполняемого файла. Activity отдельно отмечает потерянные наблюдения и события с опоздавшей временной меткой.
- Rules: глобальные настройки и до 128 профилей приложений. Для чтения, записи файлов, изменений реестра, сетевых соединений и запуска дочерних процессов отображаются решения Observe / Ask / Block.
- Профиль приложения создаётся после успешной проверки файла и сопоставляется по точной строке полного пути плюс SHA-256 файла на диске. PID не используется как постоянная идентичность. Новые профили получают текущие глобальные настройки при создании; дальнейшие изменения профиля отделены от глобальных настроек.
- Глобальные настройки и до 128 профилей сохраняются в каталоге локальных данных текущего пользователя Windows. Используется ограниченный JSON, атомарная запись и резервная копия последнего корректного файла. При повреждении основного файла программа пытается восстановить настройки из проверенной резервной копии. Файлы размером более 1 МиБ, неизвестная версия схемы и некорректные профили отклоняются. Удаление профилей через интерфейс пока не реализовано. Правила не перехватывают события и не применяются к Windows.
- Добавлен экспериментальный WMI-адаптер: отдельный COM MTA worker подписывается на Win32_ProcessStartTrace/StopTrace и передаёт нормализованные события в собственную ограниченную очередь. В Activity предусмотрены явные Start/Stop, просмотр состояния, ошибок и потерь. На одной реальной Windows 11 системе под обычной учётной записью обе проверки получили Access Denied до доставки событий; успешная работа, полнота доставки и остановка остаются непроверенными. Отдельно сохранён ручной PowerShell 5.1 preflight `scripts/probe-wmi-process-events.ps1`. Для проверки самого native COM worker запусти из обычной, не повышенной PowerShell-консоли: `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-wmi-process-source.ps1`. Тест запускает 12 короткоживущих процессов параллельно и проверяет start/stop для каждого PID, естественное завершение, потери, дубликаты и чистую остановку worker.
- Windows CI дополнительно проверяет синтаксис всех PowerShell-сценариев.
- В About добавлена read-only диагностика потенциального доступа к ETW по группам текущего токена. Она не запускает ETW, не запрашивает повышение прав и не меняет членство в группах.
- Нативная очередь событий имеет версионированные заголовки, проверку полезной нагрузки, ограниченную SPSC-память и пакетное чтение с безопасным повтором непоместившейся записи. Для неё создан непрозрачный C-owned мост: атомики и указатели остаются внутри C, а Blood использует мост для передачи нормализованных событий, полученных сравнением ручных снимков процессов. Нормализованная история ручных снимков и WMI хранится отдельно. WMI worker — экспериментальный встроенный источник, который запускается вручную из Activity; на одной проверенной обычной Windows 11 учётной записи запуск подписки был отклонён с Access Denied; успешная работа на других конфигурациях не подтверждена. ETW, файловый и реестровый сборщики пока не реализованы.


## Полная установка Windows 11

Открой PowerShell. Команда ниже установит Git (если его нет), клонирует рабочую ветку и запустит единый установщик зависимостей и сборки:

```powershell
$ErrorActionPreference = 'Stop'
Set-ExecutionPolicy -Scope Process Bypass -Force
if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    throw 'Install Microsoft App Installer / WinGet first.'
}
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    winget install --id Git.Git --exact --source winget --accept-package-agreements --accept-source-agreements
    if ($LASTEXITCODE -ne 0) { throw 'Git installation failed.' }
    $env:Path += ';C:\Program Files\Git\cmd'
}
$repo = Join-Path $HOME 'AppIsolation'
if (Test-Path (Join-Path $repo '.git')) {
    $originUrl = (& git -C $repo remote get-url origin 2>$null | Out-String).Trim()
    $allowedOrigins = @(
        'https://github.com/Resetpon/AppIsolation'
        'https://github.com/Resetpon/AppIsolation.git'
        'git@github.com:Resetpon/AppIsolation'
        'git@github.com:Resetpon/AppIsolation.git'
    )
    if ($LASTEXITCODE -ne 0 -or $allowedOrigins -notcontains $originUrl) {
        throw "The existing AppIsolation folder has an unexpected Git origin ('$originUrl'). Move it aside or clone the official repository into a new folder."
    }

    $localChanges = (& git -C $repo status --porcelain --untracked-files=normal 2>&1 | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw 'Could not inspect the existing repository status.' }
    if ($localChanges) {
        throw 'The existing AppIsolation repository has local changes. Commit or stash them before running the updater; no files were changed.'
    }

    git -C $repo fetch origin
    if ($LASTEXITCODE -ne 0) { throw 'Git fetch failed.' }
    git -C $repo checkout feature/process-inventory-0.2.0
    if ($LASTEXITCODE -ne 0) { throw 'Checkout failed.' }
    git -C $repo pull --ff-only origin feature/process-inventory-0.2.0
    if ($LASTEXITCODE -ne 0) { throw 'Fast-forward update failed.' }
} elseif (Test-Path -LiteralPath $repo) {
    throw "The folder '$repo' already exists but is not a Git clone. Move it aside before installation."
} else {
    git clone --branch feature/process-inventory-0.2.0 --single-branch https://github.com/Resetpon/AppIsolation.git $repo
    if ($LASTEXITCODE -ne 0) { throw 'Git clone failed.' }
}
Set-Location $repo
.\scripts\setup-windows.ps1
```

Установщик проверяет Windows 11 x64 и 64-битную PowerShell, устанавливает/обновляет LLVM (Clang 16+ и lld-link), Microsoft Visual C++ Build Tools с C++ workload, Windows 11 SDK 26100 и MSVC x64 compiler, затем устанавливает закреплённый Blood 0.0.28, запускает проверки и собирает приложение. Если SDK отсутствует в уже установленном Visual Studio, установщик добавляет его через Visual Studio Installer. WinGet или Visual Studio Installer могут запросить подтверждение/UAC. При установке VS Build Tools не закрывай окно до завершения.

После сборки приложение находится в `dist\AppIsolation.exe`. Для проверки источников открой **обычную, не запущенную от администратора** PowerShell-консоль:

```powershell
cd $HOME\AppIsolation
.\scripts\test-process-snapshot-source.ps1
.\scripts\test-wmi-process-source.ps1
.\scripts\collect-support-bundle.ps1
```

Toolhelp smoke-test запускает дочерний процесс, проверяет предполагаемые события запуска/завершения для точного PID и сохраняет метрики выборок и очереди в `diagnostics\process-snapshot-smoke.json`. Скрипт отказывается работать из повышенной консоли и не меняет системные настройки безопасности. WMI-тест независим и может получить Access Denied, если текущей учётной записи запрещена подписка.

Последняя команда создаст `diagnostics\AppIsolation-support-*.zip` с версиями инструментов, ревизией Git, журналом сборки и JSON-результатами WMI и Toolhelp smoke-test. Передавай этот ZIP в ChatGPT для анализа. Он не содержит исходников проекта, исполняемого файла, переменных окружения или токенов; пути профиля пользователя в журнале редактируются.

Сборка и диагностика не предоставляют ChatGPT прямой доступ к твоему компьютеру: для анализа нужно прикрепить созданный ZIP к сообщению.

## Ограничения безопасности

SHA-256 описывает файл, который находится по указанному пути во время проверки. Он не доказывает, что байты уже загруженного в память процесса совпадают с файлом на диске. Путь и хеш не являются криптографической идентичностью процесса. Отображаемое имя издателя сертификата — справочная информация, а не доказательство реальной личности компании.

Проверка Authenticode использует локальные данные Windows; онлайн-проверка отзыва сертификатов отключена. Снимки процессов и сетевых соединений делаются раздельно. Activity пропускает процессы, которые запустились и завершились между двумя обновлениями.

Ни один из экранов Rules пока не блокирует действия и не меняет настройки безопасности Windows. Это только модель предварительных решений. Не считайте программу антивирусом, песочницей или готовой системой изоляции.

## Сборка в Windows 11

Требуются Windows 11 x64, Git, Blood 0.0.28, Clang, lld-link, Visual Studio Build Tools с C++ workload и Windows SDK.

Для полной установки зависимостей, тестов и сборки выполни команду из раздела установки выше. Также после клонирования репозитория можно запустить `INSTALL_WINDOWS.bat` двойным щелчком. Оба способа вызывают один и тот же PowerShell-установщик. Он использует WinGet и официальный installer Blood 0.0.28; Visual Studio Installer может запросить UAC. Он не меняет политики безопасности Windows.

```powershell
.\scripts\setup-windows.ps1
```

Сборка создаёт `dist\AppIsolation.exe`, компилирует WMI smoke harness и запускает Blood/PowerShell/native проверки, если инструменты доступны.

Сценарий `scripts/build.ps1` по умолчанию использует для Blood переносимую цель CPU `generic`, если переменная `BLOOD_CPU` не задана. Это исключает зависимость сборки от специфичных инструкций конкретного процессора. Явно заданное значение `BLOOD_CPU` сохраняется; временное изменение окружения процесса восстанавливается после завершения сценария.

Подробности: [план разработки](docs/ROADMAP.md), [модель безопасности](docs/SECURITY_MODEL.md), [стратегия тестирования](docs/TESTING.md), [архитектура сбора событий](docs/EVENT_COLLECTION_ARCHITECTURE.md), [исследование источников ETW и ограничений прав](docs/PROCESS_ETW_SOURCE_RESEARCH.md).

## Принципы

- Одна версия, бесплатная для всех.
- Локальная работа без обязательного аккаунта, облака и телеметрии.
- Минимальные привилегии и отсутствие автоматических разрушительных действий.
- Никаких заявлений о защитной изоляции до тестирования механизмов Windows и независимого аудита.

## Лицензия

GPL-3.0-or-later. См. [LICENSE](LICENSE).
