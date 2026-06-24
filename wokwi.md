# Запуск pico-spec в Wokwi Simulator (VS Code)

Гайд по симуляции прошивки RP2040 (плата ZERO) в Wokwi: как запустить, как смотреть
вывод UART, светодиод и сигналы на пинах, как отлаживать по GDB.

> **Сразу о границах симуляции** (детали в конце):
> - У Wokwi **нет HDMI/DVI-вывода** → картинки и OSD-оверлея не будет.
> - RP2040 в Wokwi **функционально точен, но не потактово** → тайминги/производительность
>   (в т.ч. probe-бюджет HDMI-аудио) недостоверны.
> - Для полной загрузки эмулятору нужна **SD с ROM-образами**.
>
> Реальная польза Wokwi здесь: пошаговая GDB-отладка boot/init/логики и чтение UART-логов.

---

## 1. Какие файлы созданы

| Файл | Назначение |
|------|-----------|
| `wokwi.toml` | Конфиг Wokwi: пути к `.uf2`/`.elf`, порт GDB-сервера (3333) |
| `diagram.json` | Схема: `wokwi-pi-pico` (RP2040) + microSD (SPI0) + Serial Monitor (UART0) |
| `.vscode/launch.json` | Конфиг Cortex-Debug — attach к GDB-серверу Wokwi |

Схема `diagram.json`:
- **Pico (RP2040)** — `wokwi-pi-pico`.
- **microSD** на ZERO-пинах SPI0: SCK=GP18, MOSI=GP19, MISO=GP20, CS=GP21.
- **Serial Monitor** на UART0: GP16 (TX) → монитор RX, GP13 (RX) → монитор TX.
- Встроенный **LED = GP25**.

---

## 2. Что нужно установить

1. **VS Code расширения:**
   - `Wokwi Simulator` (id: `wokwi.wokwi-vscode`) — нужен бесплатный токен: команда
     **«Wokwi: Request a New License»**, разовый логин в браузере.
   - `Cortex-Debug` (id: `marus25.cortex-debug`) — для отладки по GDB.
2. **ARM GDB** на PATH: `arm-none-eabi-gdb` (уже есть в `/opt/homebrew/bin`).
3. **Собранная прошивка** (см. ниже).

---

## 3. Сборка прошивки

Чтобы в Wokwi был **вывод в UART**, прошивку надо собрать с `-DZERO_DBG_UART=ON`
(иначе stdio/UART выключены и монитор будет пустым). Probe оставляем для полноты:

```bash
export PICO_SDK_PATH=/Users/e.belyakovtsev/pico/pico-sdk
cmake -B build_zero_probe -S . -G "Unix Makefiles" \
      -DZERO=ON -DHDMI_AUDIO_BUDGET_PROBE=ON -DZERO_DBG_UART=ON \
      -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build_zero_probe --parallel 8
```

Результат (на него ссылается `wokwi.toml`):
```
build_zero_probe/bin/MinSizeRel/z0p1-spec-VGA-HDMI-1.2.23.uf2
build_zero_probe/bin/MinSizeRel/z0p1-spec-VGA-HDMI-1.2.23.elf
```
> Сменил билд-папку или имя — поправь `firmware`/`elf` в `wokwi.toml` и `executable`
> в `.vscode/launch.json`.

---

## 4. Как запустить симуляцию

**Простой запуск (без отладки):**
1. Открой `diagram.json` в VS Code.
2. Нажми **▶ (Play)** в углу окна схемы, или Command Palette →
   **«Wokwi: Start Simulator»**.
3. Симуляция стартует, на схеме «оживает» плата (мигает LED GP25 на boot).

**Пауза/стоп** — кнопки на панели схемы; рестарт — повторный Play.

---

## 5. Вывод в UART (Serial Monitor)

Прошивка пишет `Debug::log(...)` в **UART0 (GP16 TX), 115200 8N1** (когда собрана с
`ZERO_DBG_UART=ON`). В `diagram.json` этот пин заведён на виртуальный `$serialMonitor`.

**Как смотреть** (Wokwi не делает отдельной панели как Arduino IDE — вывод идёт в
терминал/Output VS Code, и только когда прошивка реально шлёт байты):
- **Terminal**: `View → Terminal` — Wokwi при старте создаёт свой терминал; проверь
  список терминалов в правом верхнем углу панели.
- **Output**: `View → Output` (`Cmd+Shift+U`) → в выпадающем списке справа выбери канал
  со словом **Wokwi**.
- **Точное имя команды/панели зависит от версии расширения**: `Cmd+Shift+P` → набери
  **`Wokwi`** и посмотри доступные команды (там будет нужная *Serial*/*Output*).
- Пусто? Скорее всего загружен старый `.uf2` без `ZERO_DBG_UART` (UART выключен), либо
  прошивка зависла до первого лога (нет SD-образа) — см. §9.

**Параметры:** 115200 бод, 8N1. (Базовый `PICO_DEFAULT_UART_BAUD_RATE` Pico SDK.)

**Что увидишь (в probe-сборке):**
- Сразу на старте — ранний heartbeat (3 раза), доказывает, что UART-тракт жив и загрузка
  дошла до `main()`:
  ```
  === HDMI_AUDIO_BUDGET_PROBE build: UART alive (115200 8N1) ===
  ```
- Дальше — обычные строки инициализации (`Debug::log`).
- Раз в ~4 с — **вердикт probe прямо в UART** (не только в OSD/HDMI):
  ```
  [HDMI-PROBE] line=31746ns isr=...ns isr+enc=...ns encCost=...ns slack=...ns -> AUDIO FITS|NO ROOM
  ```

> **Диагностика по heartbeat:** видишь `UART alive`, но дальше тишина и нет `[HDMI-PROBE]`
> — значит UART исправен, а загрузка **зависает позже** (почти всегда — монтирование SD/ROM,
> которого нет в Wokwi; см. §9). Не видишь даже `UART alive` — проверь, что прошивка собрана
> с `-DZERO_DBG_UART=ON` и монитор слушает GP16.

> Нюанс: без `ZERO_DBG_UART=ON` `stdio_init_all()` не вызывается и `PICO_DEFAULT_UART`
> не определён → монитор молчит. Это не баг Wokwi, а конфигурация прошивки.

---

## 6. Светодиод (LED)

- На ZERO `PICO_DEFAULT_LED_PIN = 25`. В `wokwi-pi-pico` встроенный LED как раз на **GP25**,
  поэтому его мигание (boot-индикация из `main.cpp`) видно прямо на плате в схеме —
  ничего дополнительно подключать не надо.
- Хочешь отдельный «внешний» индикатор на любом GPIO — добавь в `diagram.json` часть
  `wokwi-led` + резистор, например на GP25:
  ```json
  { "type": "wokwi-led", "id": "led1", "top": -40, "left": -60, "attrs": { "color": "green" } },
  { "type": "wokwi-resistor", "id": "r1", "top": -40, "left": -120, "attrs": { "value": "220" } }
  ```
  и соединения:
  ```json
  [ "pico.GP25", "r1.1", "green", [] ],
  [ "r1.2", "led1.A", "green", [] ],
  [ "led1.C", "pico.GND", "black", [] ]
  ```
  LED светится по логическому уровню пина в реальном времени.

---

## 7. Сигналы на пинах (логический анализатор / VCD)

Чтобы смотреть **формы сигналов** (UART-биты, SPI к SD, тактирование), добавь в схему
логический анализатор `wokwi-logic-analyzer` — он пишет файл `wokwi-logic.vcd`.

1. В `diagram.json` добавь часть:
   ```json
   { "type": "wokwi-logic-analyzer", "id": "la1", "top": 120, "left": 0, "attrs": {} }
   ```
2. Заведи интересующие пины на каналы D0..D7, например SPI к SD и UART:
   ```json
   [ "pico.GP18", "la1.D0", "green",  [] ],
   [ "pico.GP19", "la1.D1", "blue",   [] ],
   [ "pico.GP20", "la1.D2", "purple", [] ],
   [ "pico.GP21", "la1.D3", "orange", [] ],
   [ "pico.GP16", "la1.D4", "yellow", [] ]
   ```
3. Запусти симуляцию, поработай несколько секунд, останови.
4. В корне проекта появится **`wokwi-logic.vcd`**. Открой его просмотрщиком волн:
   - GTKWave, или **Surfer**, или расширение VS Code **WaveTrace** — все читают VCD.

> Визуально текущий логический уровень любого пина также подсвечивается на самой схеме
> во время симуляции (зелёный/серый), но для тайминга нужен именно VCD.

---

## 8. Отладка по GDB (брейкпоинты, шаги, регистры)

1. Command Palette → **«Wokwi: Start Simulator and Wait for Debugger»**
   (поднимает GDB-сервер на порту `gdbServerPort` из `wokwi.toml` = **3333**).
2. Перейди на вкладку **Run and Debug**, выбери конфиг
   **«Wokwi: Attach ZERO (RP2040)»**, нажми **F5**.
3. Cortex-Debug подключится к `localhost:3333`, остановится на `main` (`runToEntryPoint`).
4. Доступно: брейкпоинты, пошаговое исполнение, стек, локальные/глобальные переменные,
   просмотр периферии через SVD (`rp2040.svd` уже прописан в `launch.json`).

`launch.json` (ключевое):
```jsonc
"type": "cortex-debug", "request": "attach",
"servertype": "external", "gdbTarget": "localhost:3333",
"executable": ".../z0p1-spec-VGA-HDMI-1.2.23.elf",
"device": "RP2040", "runToEntryPoint": "main"
```

---

## 9. SD-образ `sdcard.img` (уже подключён)

В схеме microSD заведён на образ `sdcard.img` (16 МБ, FAT16) — он уже создан в корне проекта
и прописан в `diagram.json`:
```json
{ "type": "wokwi-microsd-card", "id": "sd1", "top": -120, "left": 230,
  "attrs": { "imageFile": "sdcard.img" } }
```

**Почему образ минимальный (без ROM-файлов):**
- **ZX ROM-ы вшиты в прошивку** (`src/roms/*`), на SD их класть не нужно.
- Прошивка **толерантна** к пустой/отсутствующей карте: при старте сама создаёт дерево
  каталогов (`/.config/pico-spec`, `/spec`, `/spec/screenshots`, `/spec/snapshots`, `/tmp`),
  а при отсутствии конфига берёт дефолты. Поэтому достаточно **валидного FAT-тома**.

**Пересоздать образ** (например, увеличить размер под игры):
```bash
./tools/make_sdcard_img.sh sdcard.img 32   # 32 МБ
```
Скрипт форматирует FAT16 через `newfs_msdos` и **не монтирует** том в macOS (иначе туда
попадут `.Spotlight-V100` / `._*`-файлы, которые засветятся в файловом браузере прошивки).

**Положить игры/диски на образ** (TRD/SCL/TAP/Z80/SNA): нужен mtools (без root), например
`brew install mtools`, затем:
```bash
mcopy -i sdcard.img game.trd ::/spec/
```
(или однократно смонтировать через Finder и почистить `._*` перед использованием).

> Даже с образом картинки в Wokwi не будет (нет HDMI). Польза — пройти дальше инициализации
> файловой системы и отлаживать SPI/FatFS-тракт. **Важно:** заработает только если SPI-драйвер
> SD проекта совместим с моделью `wokwi-microsd-card`; если нет — `disk_initialize` вернёт
> ошибку, но загрузка **всё равно продолжится** (карта не обязательна).

---

## 10. Ограничения Wokwi для этой прошивки (резюме)

1. **Нет HDMI/DVI** → видео и OSD (включая probe-оверлей) не отображаются.
2. **Не потактовая модель** RP2040 → измерения времени/производительности недостоверны;
   probe-бюджет HDMI-аудио мерить только на реальном ZERO.
3. **SD не обязательна** (ROM-ы вшиты, загрузка толерантна к её отсутствию), но образ
   `sdcard.img` подключён для отладки FatFS-тракта — см. §9.

**Подходит для:** GDB-отладки boot/init/драйверов, чтения UART-логов, проверки логики SPI/UART
по VCD. **Не подходит для:** оценки видео, звука по HDMI и реального тайминга.

---

См. также: `emulation.md` (что эмулируется), `CLAUDE.md` (карта GPIO по платам, в т.ч. ZERO).
