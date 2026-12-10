# TBOI Better Coop

[Русский](#русский) · [English](#english)

## Русский

**TL;DR** — Экспериментальный мод для приватного онлайн-кооператива вдвоём в **The Binding of Isaac: Repentance+** на Windows (Steam). Мод сделан с помощью Codex, чтобы после вылета было проще вернуться в забег и продолжить играть вместе.

- **Возврат на том же этаже.** Второй игрок может войти в текущий забег при переходе хоста в подходящую комнату, без ожидания следующего этажа.
- **Сохранение и продолжение онлайн-забега.** Хост может сохранить состояние обоих игроков и позднее продолжить забег с тем же напарником.

### Установка и запуск

1. Закройте игру и положите `winmm.dll` из архива `TBOI-Better-Coop-win32.zip` в разделе **Releases** или из папки `build` рядом с `isaac-ng.exe`. Если в папке игры уже есть `winmm.dll` от другого мода, сначала сделайте копию существующего файла.
2. В Steam откройте свойства игры → **Общие** → **Параметры запуска**. Укажите нужную строку из таблицы и запустите игру через Steam.

| Кто и когда запускает игру | Параметры запуска |
| --- | --- |
| Хост начинает новый забег с возвратом через дверь и сохранением | `-RoomRejoin -SaveOnline` |
| Второй игрок с возвратом через дверь | `-RoomRejoin` |
| Хост продолжает сохранённый забег | `-RoomRejoin -ResumeOnline` |

Для входа через дверь у обоих игроков должна стоять одна версия мода. v27 рассчитана на Steam-сборку Repentance+ с SHA-256 `isaac-ng.exe`, начинающимся на `C8337B95`. Для сборки `024ED730` используйте v23. Для сборки (`11467365`) используйте v20. Для beta/J460 используйте v19. Если после обновления Steam изменится `isaac-ng.exe`, мод покажет предупреждение и отключит свои функции. Для удаления мода уберите его `winmm.dll` из папки игры.

### Переведённые описания предметов

Добавьте `-Language=ru` к параметрам запуска Steam. Вместо `ru` подойдут и другие языки EID: `uk`, `de`, `es`, `fr`, `it`, `pl`, `pt-br`, `cs`, `ro`, `tr`, `vi`, `ja`, `ko`, `zh-cn`, а также `bg`, `el`, `nl` и `pt` с неполными таблицами. Меню игры для языков, которых в ней нет, остаётся на русском (`uk`, `bg`) или английском. [Полный список](LOCALIZATION.md#коды-языков)

**Перевод описаний работает только с установленным модом [External Item Descriptions](https://steamcommunity.com/sharedfiles/filedetails/?id=836319872) (EID).** Better Coop не содержит своих переводов предметов, а берёт тексты из EID. Без EID параметр `-Language` меняет только язык меню, а описания остаются штатными.

Если EID установлен в папке `mods`, Better Coop прочитает таблицы выбранного языка и покажет описания во встроенных подсказках в комнате и в разделе **My Stuff**, в том числе в онлайне. Включать EID в меню модов для этого не нужно. Параметр **Item Descriptions** в настройках самой игры должен быть включён. Условия открытия подсказок остаются штатными. Клавиша **F8** переключает описания между переводом EID и штатным текстом игры для сравнения. Переключение действует только у вас и не влияет на забег.

Папка **BetterCoop** из архива переводит строки Repentance+, которых нет в русской таблице игры: неопознанные предметы и результаты Flip и Spindown. [Формат языкового пакета](LOCALIZATION.md) · [External Item Descriptions в Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=836319872)

### Благодарности

Отдельное спасибо всем разработчикам и переводчикам [External Item Descriptions](https://github.com/wofsauge/External-Item-Descriptions). Все переведённые описания предметов в Better Coop — их работа. Если описания вам пригодились, поставьте EID лайк в Steam Workshop.

### Hat trick! в сетевом коопе

Фикс включён по умолчанию. Чтобы отключить его, добавьте `-DisableHatTrickOnline` в параметры запуска Steam. Она открывается на очередной победе, если штатная серия сетевых побед достигла трёх и вы участвовали с начала этого забега. Учитываются победы, которые игра записывает в эту серию. Серии дневных забегов и обычные одиночные серии ведутся отдельно.

### Серии в онлайн-Daily

После завершённого рейтингового онлайн-Daily победа сбрасывает личную серию поражений, а поражение сбрасывает серию побед. `BEST STREAK` обновляется, когда текущая серия побед превышает личный рекорд. Фикс включён по умолчанию и применяется на каждом клиенте при переносе нового результата в личное сохранение.

### Два The Forgotten в коопе

Когда оба The Forgotten находятся в форме души, возвращение первого игрока в тело может передвинуть костяное тело второго. Better Coop по умолчанию ограничивает перенос телом того игрока, который переключился. Для совместной игры используйте одну и ту же сборку и настройку фикса у обоих игроков. Чтобы отключить его, добавьте `-DisableForgottenSoulFix` в параметры запуска Steam. В `log.txt` ищите `forgotten_soul_fix_ready` для включённого исправления или `forgotten_soul_fix_disabled` для отключённого.

### Диагностика фризов

Добавьте `-NetTrace` в параметры запуска Steam обоих игроков. Его можно использовать отдельно или вместе с остальными параметрами мода. После игры пришлите с обоих ПК последние папки из `tools/IsaacNetDiag/net-trace`. Успешный запуск отмечается строкой `net_trace_ready` в `log.txt`.

По номеру кадра и поколению забега можно сопоставить упаковку кадра, результат передачи сетевому слою, получение и итог обработки. `wait_input` отмечает, какого игрока ждёт симуляция, а `has_frame` показывает, есть ли нужный кадр в его буфере. `input_processed` с `result=0` означает, что кадр не был добавлен при этом вызове. Например, игра могла получить дубликат или отложить кадр. `trace_rows_lost` отмечает пропуск строк самой диагностики. Для каждой сессии хранятся два файла по 64 МиБ с циклической перезаписью. В них нет SteamID, IP-адресов и содержимого ввода.

**`-WireTrace`** включает `-NetTrace` и запрашивает разрешение Windows на захват через PktMon при первом онлайновом забеге. Закройте игру штатно, чтобы захват сохранился как `network.pcapng` в папке NetTrace этого запуска. Запись кольцевая, до 128 МиБ и до трёх часов. `capture-status.txt` содержит статус PktMon, `markers.tsv` отмечает начало, конец и появление портов вне фильтра. Захват содержит сетевые адреса и начало UDP-данных. Для диагностики передавайте папки обоих игроков приватно.

**`-UdpProbe=АДРЕС:33123`** включает `-NetTrace` и отправляет 30 тестовых UDP-сообщений в секунду на указанный IPv4-адрес. Разрешение Windows для этого параметра не нужно. `udp-probe.tsv` хранит RTT и тайм-ауты после 1,5 с. Сверка с `probe-server.tsv` по `session` и `sequence` показывает, дошёл ли запрос до VDS и отправил ли сервер ответ. Проверка измеряет маршрут до VDS. Steam может использовать другой маршрут.

На VDS с Python 3.8+ подготовьте общий ключ и запустите сервер из папки с `udp_probe_server.py`.

```sh
umask 077
python3 -c 'import secrets; print(secrets.token_hex(32))' > probe-key.txt
python3 udp_probe_server.py --port 33123 --key-file probe-key.txt
```

Разрешите входящий UDP на выбранный порт VDS. Поместите тот же ключ на обоих ПК в `BetterCoop/diagnostics/probe-key.txt`. Храните ключ приватно. Для совместной проверки укажите в Steam `-WireTrace -UdpProbe=АДРЕС:33123` у обоих игроков вместе с обычными параметрами запуска. Часы VDS и компьютеров должны расходиться менее чем на две минуты. Используйте скрипт сервера из текущего архива, чтобы оба клиента могли отправлять пробы на полной частоте.

Для проверки без игры запустите `BetterCoop/diagnostics/udp_probe_client.py` на Windows или Linux с Python 3.8+. Используйте тот же IPv4-адрес VDS и ключ. Команда ниже запускается из папки со скриптом и ключом.

```sh
python3 udp_probe_client.py 192.0.2.10 --port 33123 --seconds 60
```

В PowerShell используйте `py -3` вместо `python3`. Клиент печатает сводку RTT и тайм-аутов, а также путь к отдельному TSV. Для сравнения запустите тесты одновременно.

### Как вернуться на том же этаже

1. Второй игрок снова входит в приватное лобби или лобби для друзей и ждёт.
2. Хост проходит через обычную дверь из одной зачищенной комнаты в другую. Перед переходом проверьте [условия спавна](#известные-ограничения).
3. Как только хост пересёк дверь, обоим нужно отпустить клавиши и стики. Не трогайте управление, пока второй игрок не загрузится. Если случился рассинхрон (`DESYNCED`), пусть второй игрок снова войдёт в лобби, а хост попробует другую комнату.

### Как сохранить и продолжить забег

1. Чтобы сохранить забег, хост штатно выходит первым из стабильной зачищенной комнаты, пока оба игрока ещё находятся в забеге.
2. Чтобы продолжить, хост перезапускает игру с `-RoomRejoin -ResumeOnline`, создаёт приватное лобби или лобби для друзей, приглашает того же игрока и запускает забег через меню лобби.
3. `-ResumeOnline` также включает сохранение при следующем выходе. Для нового забега замените его на `-SaveOnline`.

У хоста есть один слот чекпоинта в `tools/IsaacNetDiag/saves/online-run.ind` относительно папки игры. v27 читает файлы чекпоинтов v26, v25, v24, v20 и v19. Продолжение забега, сохранённого в beta/J460, в release ещё не проверено вдвоём. Новое успешное сохранение заменяет предыдущее. Продолжение чекпоинта на новой сборке игры ещё требует проверки вдвоём.

### Известные ограничения

Используйте мод **на свой страх и риск**. Возможны рассинхрон, зависание и потеря прогресса.

Для входа на том же этаже хост должен пройти через обычную дверь между двумя зачищенными комнатами. В комнате назначения не должно быть пикапов (например, монет, бомб, ключей или предметов на пьедесталах) и автоматов. Стартовая комната этажа всегда пропускается.

Для спавна подойдёт обычная зачищенная комната, где вы уже подобрали награду. Проверьте, что центр свободен и от него можно пройти к двери. При загрузке игроки могут появиться в центре, а камни или ямы вокруг могут перекрыть выход.

### Сборка

Установите Visual Studio с инструментами C++ для x86 и Windows SDK. Выполните `Build.cmd` в корне репозитория. Готовый файл появится в `build/winmm.dll`.

## English

**TL;DR** — An experimental mod for two-player private online co-op in **The Binding of Isaac: Repentance+** on Windows (Steam). It was built with help from Codex to make it easier to get back into a run after a disconnect and keep playing together.

- **Rejoin on the same floor.** The second player can enter the active run when the host moves to a suitable room, without waiting for the next floor.
- **Save and resume online runs.** The host can save both players' progress and continue the run later with the same partner.

### Installation and launch

1. Close the game and place `winmm.dll` from `TBOI-Better-Coop-win32.zip` under **Releases**, or from the `build` directory, next to `isaac-ng.exe`. If another mod already provides a `winmm.dll` in the game folder, make a copy of that file first.
2. In Steam, open the game's properties → **General** → **Launch Options**. Enter the appropriate line below and launch the game through Steam.

| Who is launching and when | Launch options |
| --- | --- |
| Host starting a new run with room rejoin and checkpoints | `-RoomRejoin -SaveOnline` |
| Second player using room rejoin | `-RoomRejoin` |
| Host resuming a saved run | `-RoomRejoin -ResumeOnline` |

Both players need the same version of the mod for room rejoin. v27 targets the Steam build of Repentance+ whose `isaac-ng.exe` SHA-256 starts with `C8337B95`. Use v23 for build `024ED730`. Use v20 for build (`11467365`). Use v19 for beta/J460. If a Steam update changes `isaac-ng.exe`, the mod displays a warning and disables its features. To uninstall the mod, remove its `winmm.dll` from the game folder.

### Translated item descriptions

Add `-Language=ru` to the Steam launch options. Other EID languages work in place of `ru`: `uk`, `de`, `es`, `fr`, `it`, `pl`, `pt-br`, `cs`, `ro`, `tr`, `vi`, `ja`, `ko`, `zh-cn`, plus `bg`, `el`, `nl`, and `pt` with partial tables. For languages the game lacks, menus stay in Russian (`uk`, `bg`) or English. [Full list](LOCALIZATION.md#language-codes)

**Translated descriptions require the [External Item Descriptions](https://steamcommunity.com/sharedfiles/filedetails/?id=836319872) (EID) mod.** Better Coop ships no item translations of its own and takes all description text from EID. Without EID, `-Language` only changes the menu language and descriptions stay native.

If EID is installed in the game's `mods` directory, Better Coop reads the selected language's data tables and displays them in built-in room tooltips and **My Stuff**, including online. EID can stay disabled in the Mods menu. Keep the game's **Item Descriptions** setting enabled. The game's description unlock rules still apply. Press **F8** to switch descriptions between the EID translation and the game's native text for comparison. The switch is local and does not affect the run.

The **BetterCoop** folder from the ZIP translates Repentance+ strings missing from the game's Russian table: unidentified items and Flip and Spindown results. [Language pack format](LOCALIZATION.md#english) · [External Item Descriptions on Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=836319872)

### Credits

Special thanks to all developers and translators of [External Item Descriptions](https://github.com/wofsauge/External-Item-Descriptions). Every translated item description in Better Coop is their work. If you find them useful, consider rating EID on the Steam Workshop.

### Hat trick! in online co-op

The fix is enabled by default. Add `-DisableHatTrickOnline` to the Steam launch options to turn it off. It unlocks after a counted win when the game's online winning streak reaches at least three and you were present from the start of that run. Daily Run and regular offline streaks are tracked separately.

### Online Daily streaks

After a finished ranked Online Daily, a win resets the player's loss streak and a loss resets their win streak. `BEST STREAK` updates when the current win streak exceeds the player's personal record. The fix is enabled by default and runs on each client when the new result is merged into their save.

### Two Forgotten players in co-op

When both Forgotten players are in Soul form, the first player switching back can move the second player's bone body. By default, Better Coop limits the teleport to the bone body of the player who switched. Both players should use the same build and fix setting. Add `-DisableForgottenSoulFix` to the Steam launch options to turn it off. Look for `forgotten_soul_fix_ready` or `forgotten_soul_fix_disabled` in `log.txt`.

### Diagnosing freezes

Add `-NetTrace` to both players' Steam launch options. It works on its own or alongside the other flags. After playing, collect the latest folders from `tools/IsaacNetDiag/net-trace` on both PCs. `net_trace_ready` in `log.txt` confirms that tracing started.

Use the frame and run generation to match serialization, the result of handing the message to the network backend, dequeueing, and processing. `wait_input` shows which player the simulation is waiting for, and `has_frame` shows whether that player's buffer contains the requested frame. `input_processed` with `result=0` means the frame was not inserted on that call. The game may have seen a duplicate or deferred the frame. `trace_rows_lost` reports missing diagnostic rows. Each session retains two rotating 64 MiB files. They contain no Steam IDs, IP addresses, or raw player input.

**`-WireTrace`** enables `-NetTrace` and requests Windows elevation for PktMon capture when the first online run starts. Exit the game normally to save `network.pcapng` in that launch's NetTrace folder. The capture uses a 128 MiB ring and runs for up to three hours. See `capture-status.txt` for PktMon status and `markers.tsv` for capture boundaries and ports outside the filter. Captures contain network addresses and the beginning of UDP payloads. Share both players' folders privately.

**`-UdpProbe=ADDRESS:33123`** enables `-NetTrace` and sends 30 authenticated UDP probes per second to the specified IPv4 address. This option requires no elevation. See `udp-probe.tsv` for round-trip times and 1.5-second timeouts. Match `session` and `sequence` against `probe-server.tsv` to see whether the request reached the server and whether it sent a reply. This measures the route to the probe server. Steam may use a different route.

On a server you control, use Python 3.8+ and run these commands from the directory containing `udp_probe_server.py`.

```sh
umask 077
python3 -c 'import secrets; print(secrets.token_hex(32))' > probe-key.txt
python3 udp_probe_server.py --port 33123 --key-file probe-key.txt
```

Allow inbound UDP on that server port. Place the same key in `BetterCoop/diagnostics/probe-key.txt` on both PCs and keep it private. Both players can add `-WireTrace -UdpProbe=ADDRESS:33123` alongside their normal Steam launch options. Keep the server and client clocks within two minutes of each other. Use the server script from the current archive so both clients can probe at full rate.

To run the probe without the game, use `BetterCoop/diagnostics/udp_probe_client.py` on Windows or Linux with Python 3.8+. Use the same server IPv4 address and key. Run the command from the directory containing the script and the key.

```sh
python3 udp_probe_client.py 192.0.2.10 --port 33123 --seconds 60
```

In PowerShell, use `py -3` in place of `python3`. The client prints latency and timeout statistics and the path to a separate TSV. Run the tests at the same time for comparison.

### Rejoining on the same floor

1. The second player rejoins the private or friends-only lobby and waits.
2. The host uses a regular door to move between two cleared rooms. Check the [spawn requirements](#known-limitations) before going through.
3. As soon as the host crosses the door, both players should release their keys and sticks. Keep the controls untouched until the second player finishes loading. If you see `DESYNCED`, have the second player rejoin the lobby and try a different room.

### Saving and resuming a run

1. To save, the host exits normally from a stable, cleared room while both players are still in the run.
2. To resume, the host restarts the game with `-RoomRejoin -ResumeOnline`, opens a private or friends-only lobby, invites the same player, and starts the run from the lobby.
3. `-ResumeOnline` also enables saving the next time the host exits. Switch to `-SaveOnline` to start a new run.

The host has one checkpoint slot at `tools/IsaacNetDiag/saves/online-run.ind` inside the game folder. v27 reads checkpoint files from v26, v25, v24, v20, and v19. Resuming a beta/J460 run on release still needs a two-player test. Each successful save replaces the previous checkpoint. Resuming an existing checkpoint on the new game build still needs a two-player test.

### Known limitations

Use this mod **at your own risk**. Desyncs, freezes, and lost progress are possible.

To rejoin on the same floor, the host must use a regular door between two cleared rooms. The destination must be free of pickups (such as coins, bombs, keys, or pedestal items) and machines. The floor's starting room is always skipped.

A regular cleared room where you've already collected the reward is a good choice. Check that the center is open and there is a clear path from it to the door. Players can spawn in the center, where surrounding rocks or pits may trap them.

### Building

Install Visual Studio with the x86 C++ toolset and the Windows SDK. Run `Build.cmd` from the repository root. The output is `build/winmm.dll`.
