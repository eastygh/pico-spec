# Контекст задачи — HDMI-аудио на RP2040 (ZERO) + диагностика

Файл для быстрого возврата к задаче после перезагрузки. На 2026-06-25.

## Цель

Проверить осуществимость и (если реально) приблизить **HDMI-звук на RP2040 Pico Zero**
по образцу [fruit-bat/pico-zxspectrum](https://github.com/fruit-bat/pico-zxspectrum).
Сейчас работаем над **вариантом A** — диагностический probe, который прямо на железе
измеряет, влезает ли аудио-энкодинг в бюджет CPU видео-ISR.

## ГДЕ МЫ СЕЙЧАС (статус)

**Probe v1 отработал на железе (ZERO @252МГц). Числа получены, вердикт пересчитан.**
Сделан **Probe v2** (исправлен бюджет + замер off-ISR пути) — ждём пересборку/прогон easty.

### Результаты Probe v1 (железо)
```
line period = 15.87 µs   isr(max, тяжёлая строка) = 26 µs   enc(2 пакета) = 6.23 µs
```
Probe v1 считал вердикт против ОДНОГО периода строки (15.87) → slack −16.36 → "NO ROOM".

### КЛЮЧЕВОЙ ВЫВОД: бюджет был неверный (×2)
`isr=26µs > line=15.87µs`, **но видео работает** → дедлайн физически не может быть 1 строка.
Причина — vertical pixel-doubling (`y=line>>1`, тяжёлый рендер раз в 2 строки) + ping-pong:
отрендеренный буфер DMA начинает читать **через 2 строки**. → **реальный дедлайн = 2×line =
31.74 µs**. Прослежено по `inx_buf_dma`/`dma_channel_set_read_addr` в `dma_handler_HDMI`.

Пересчёт против 31.74 µs:
- **in-ISR encode** (сегодняшний путь RP2350): 26 + 6.23 = 32.23 → over на ~0.5 µs + ноль запаса
  на джиттер → **не влезает построчно** (но буквально на волосок).
- **off-ISR splat** (вынести TERC4 из ISR, ISR только копирует 256 байт): 26 + ~0.8 ≈ 26.8 →
  **влезает с запасом ~3–4 µs**. Это и есть рабочий путь.

### Probe v2 (сделано, ждёт прогона)
- `hdmi_probe_budget_ns()` = `2×line_period` (с обоснованием pixel-doubling).
- `hdmi_probe_splat_ns` — boot-бенчмарк стоимости одной 32×uint64 копии (= off-ISR ISR-цена).
- `OSD::drawDiagnostics` показывает ОБА вердикта: `+enc(ISR)` и `+splat(off)` против 2× бюджета,
  UART-строка `[HDMI-PROBE] ... | inISR ... | offISR ...`.
- Ожидание: `+enc(ISR)` = NOROOM, `+splat(off)` = **FITS**. Это подтверждает гипотезу выноса.

### Подтверждено: аудио-энкодер УЖЕ есть в коде, но весь под `#if !PICO_RP2040`
Полный HDMI-audio путь (TERC4 LUTs, очередь пакетов, ACR/AVI/Audio InfoFrame, метеринг по
line-clock, `hdmi_di_load`) реализован и **целиком вырезан на RP2040**. На RP2350 он рабочий.
**Где живёт кодирование:** `hdmi_di_load()` (ISR, core1) для аудио-пакета зовёт
`hdmi_pack_blob(dst, qpkt->hdr, qpkt->sp)` — это и есть те 6.23 µs В ISR. Для статических блобов
(Null/ACR/InfoFrame, пред-запакованы на init) тот же `hdmi_di_load` делает просто
`for(i<32) dst[i]=src[i]` — дешёвую копию. **Вынос = заставить аудио идти по второму пути.**

### Прошлый баг (исправлен ранее)
Probe-сборка давала чёрный экран + `isr=0` + ассерт `pio_remove_program`. Исправлено флагом
`hdmi_pio_loaded` (см. ниже).

## КОРНЕВОЙ БАГ (найден и исправлен)

`drivers/hdmi/hdmi.c` `hdmi_init()`: `pio_remove_program()` вызывался **всегда**, включая
ПЕРВЫЙ вызов, когда программы ещё не добавлены → условие `assert()` в SDK ложно.
- release/NDEBUG: assert вырезан → безвредно → «версия без правок» работает.
- SDK с активными ассертами (у easty): `assert`→`abort()`→**core1 умирает**→нет картинки,
  `isr=0` (ISR не идёт на мёртвом core1). Probe-код видео НЕ ломал — лишь выявил латентный баг.
- Подтверждено: аудио на pio1, видео на pio0, `pio_clear_instruction_memory` нет → ассерт
  возможен только на первом init (remove-before-add).

**Фикс (безусловный, все платы):** флаг `static bool hdmi_pio_loaded` — remove только если
программы реально добавлены.

## ТЕКУЩИЙ ДИЗАЙН PROBE (после переделки — неинвазивный)

Опция CMake `HDMI_AUDIO_BUDGET_PROBE` (default OFF). Две независимые НЕинвазивные метрики:
1. `hdmi_isr_max_us` — видео-ISR пассивно меряет свою длительность через `time_us_32()`
   (раньше был SysTick — давал `isr=0`, убран). Ничего не добавляет в ISR, видео не трогает.
2. `hdmi_probe_enc2_ns` — одноразовый бенчмарк на старте (core1): стоимость 2× TERC4-пакетов
   (`probe_pack_once` ×2), точная работа аудио-пути RP2350. (Раньше энкодинг гонялся в живом
   ISR с переключением паритета кадров — могло срывать видео, убрано.)

Вердикт: **AUDIO FITS** если `isr_max + enc2 + 1.5µs < line_period`. Вывод: оверлей слева
сверху (`OSD::drawDiagnostics`) + в UART раз в ~4с: `[HDMI-PROBE] line=.. isr=.. encCost=.. isr+enc=.. slack=.. -> ..`.

Ключевой факт по бюджету: на ZERO `CPU_MHZ=252`, `pio_clk_div=1.0` → ядро = TMDS = 252МГц,
запаса нет; RP2350 даёт 1.5–2× тактов через делитель — этим и оплачивает аудио-энкодинг.

## ИЗМЕНЁННЫЕ ФАЙЛЫ (мои правки)

- `drivers/hdmi/hdmi.c` — (1) crash-фикс `hdmi_pio_loaded`; (2) probe-блок (бенчмарк
  `hdmi_probe_init`, `probe_pack_once`, `hdmi_probe_line_period_ns`, статика); (3) пассивный
  замер ISR в конце `dma_handler_HDMI`; (4) вызов `hdmi_probe_init()` в
  `irq_set_exclusive_handler_DMA_core1` (на core1).
- `drivers/hdmi/hdmi.h` — extern probe-символов под `#if HDMI_AUDIO_BUDGET_PROBE`.
- `src/OSDMain.cpp` / `OSDMain.h` — `OSD::drawDiagnostics()` (оверлей + UART-лог).
- `src/ESPectrum.cpp` — вызов `drawDiagnostics()` в `loop()`.
- `src/main.cpp` — ранний UART-heartbeat `=== HDMI_AUDIO_BUDGET_PROBE build: UART alive ===`
  после `stdio_init_all()`.
- `CMakeLists.txt` — опция `HDMI_AUDIO_BUDGET_PROBE` + проброс дефайна.

## СБОРКА (на машине easty)

```bash
cmake -B build_zero_probe -S . -G "Unix Makefiles" \
      -DZERO=ON -DHDMI_AUDIO_BUDGET_PROBE=ON -DZERO_DBG_UART=ON -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build_zero_probe --parallel 8
# -> build_zero_probe/bin/MinSizeRel/z0p1-spec-VGA-HDMI-1.2.23.uf2
```
`ZERO_DBG_UART=ON` обязателен для UART-вывода: UART0 **GP16(TX)/GP13(RX), 115200 8N1**
(на ZERO свободны, с HDMI GP22–29 не конфликтуют). Без флага stdio/UART выключены.

Ожидание после фикса: **картинка вернётся**, в UART реальные `[HDMI-PROBE]` с `isr ≠ 0`.

## UART на ZERO — важные факты

- Текст в UART только при `-DZERO_DBG_UART=ON` (иначе `stdio_init_all` не зовётся,
  `PICO_DEFAULT_UART` не определён, `Debug::log` молчит).
- `Debug::log` неблокирующий, **дропает байты** при полном FIFO → логи фрагментированы/перемешаны.
- `PICO_DEFAULT_LED_PIN=25` (но на ZERO GP25 в зоне HDMI 22–29).

## Wokwi (VS Code) — вспомогательная отладка

Файлы: `wokwi.toml`, `diagram.json` (pico + microSD на SPI0 18/19/20/21 + Serial Monitor
GP16/GP13), `.vscode/launch.json` (cortex-debug attach :3333), `sdcard.img` (16МБ FAT16,
пересоздать `tools/make_sdcard_img.sh`). Гайд — `wokwi.md`.
**Ограничения:** нет HDMI (картинки/оверлея не видно), не потактовый → числа probe в Wokwi
недостоверны; полезен для GDB-отладки boot/логики и чтения UART. SD не обязательна (ROM вшиты,
загрузка толерантна).

## Архитектурный вывод (для решения «делать ли B»)

- pico-spec НЕ использует PicoDVI: видео = предрассчитанные TMDS-символы в палитре
  (`conv_color[1240]`), PIO-lookup по байту-индексу. Код fruit-bat вставить нельзя.
- HDMI-аудио в проекте **уже написано**, но `#if !PICO_RP2040` (RP2350-only). Это инжекция
  Data Island в `conv_color` в построчном ISR (`hdmi_di_load`).
- Блокеры RP2040: (1) бюджет CPU на строку (главный, см. выше), (2) память (~8.6КБ буферов,
  уменьшаемо).
- Вариант B (probe сказал «впритык»): вынести TERC4-кодирование из ISR (см. дизайн ниже),
  а не запускать построчный энкодинг RP2350-кода на RP2040.

## ДИЗАЙН: off-ISR пэкер (вариант B, конкретика)

### Идея
`hdmi_di_load` (ISR) перестаёт звать `hdmi_pack_blob` для аудио. Кодирование (6.23 µs)
переезжает в нормальный контекст (core0 producer или отдельный pump). ISR для аудио-пакета
делает ту же дешёвую `for(i<32) dst[i]=src[i]`, что уже делает для Null/ACR/InfoFrame.
→ ISR-цена аудио падает с 6.23 µs до ~0.8 µs. Бюджет 31.74 µs соблюдён.

### Главный блокер — ПАМЯТЬ (специфично для RP2040)
Автор кода уже задокументировал trade-off (hdmi.c ~стр.169): сырой пакет = 36 байт,
запакованный блоб = 256 байт. Очередь `HDMI_AQ_LEN=128`:
- сырая очередь (сегодня): 128×36 ≈ **4.6 КБ**, кодирование в ISR.
- «жирная» запакованная очередь: 128×256 = **32 КБ** (+27 КБ). **Невозможно на RP2040** —
  после фреймбуфера свободно ~5 КБ (см. CLAUDE.md RP2040 constraints).

### Решение для RP2040: pre-encode ring (НЕ жирная очередь)
Не толстеть всю 128-глубокую очередь. Двухстадийно:
1. **Сырая очередь** `aq_blob` (4.6 КБ) остаётся — буфер на стол producer'а (SD/USB/flash).
2. **Малое кольцо пред-запакованных блобов**, напр. `PREENC_LEN=8` → 8×256 = **2 КБ**.
   Pump (core0 main-loop или audio-IRQ-контекст) тянет сырой пакет → `hdmi_pack_blob` →
   кладёт 256-байт блоб в кольцо, держась впереди ISR.
3. **ISR (`hdmi_di_load`)** при наличии кредита (`hdmi_au_pos`) и непустом pre-encode кольце
   поп'ает готовый блоб и копирует (дёшево). Кольцо пусто → Null-пакет (как сегодня при пустой
   очереди — кредит сохраняется, эмиссия возобновится). Метеринг по line-clock не меняется.

Δ памяти RP2040: +2 КБ (pre-encode ring) вместо +27 КБ. Помещается. Глубину `PREENC_LEN`
подбирать: ISR поп'ает ≤1 аудио-пакет на пару строк (~31.7 µs), пакетов 48к/4 ≈ 1 на 83 µs,
т.е. ~1 поп на 2–3 пары — кольца на 8 хватает с большим запасом lookahead.

### Pump — где гонять
- Вариант (а): в `hdmi_di_load` оставить только поп из кольца; pump звать из main-loop core0
  (там же, где producer пишет сырую очередь) — просто после записи сырого пакета сразу пакуем
  следующий свободный слот кольца. Минимум новой машинерии.
- Вариант (б): отдельная функция `hdmi_audio_pump()`, дёргать из `ESPectrum::loop`.
Producer уже в нормальном контексте, так что (а) часто = «producer пишет сразу запакованный
блоб в кольцо», а сырая очередь нужна лишь как стол для рывков — можно совместить.

### Объём работ (НЕ один маленький коммит)
Включение HDMI-audio на RP2040 = снять `#if !PICO_RP2040` с большого блока + добавить
pre-encode ring + перевести `hdmi_di_load` на поп-из-кольца + проверить остальные RP2040-
блокеры (память buffers, clk_div=1 без запаса). Нужна итерация на железе. Probe v2 —
доказательство тайминга ПЕРЕД этой работой.

## Связанные документы в репо

- `emulation.md` — как устроен эмулятор (общее).
- `wokwi.md` — запуск/отладка в Wokwi.
- `CLAUDE.md` — карта GPIO по платам, SAA1099, RTC, ограничения памяти RP2040.

## РЕАЛИЗОВАНО: ветка `hdmi-audio-rp2040-preencode`

Pre-encode ring сделан и собран. `.uf2`:
`build_zero_hdmiaudio/bin/MinSizeRel/z0p1-spec-VGA-HDMI-1.2.23.uf2`

### Сборка
```bash
cmake -B build_zero_hdmiaudio -S . -G "Unix Makefiles" \
      -DZERO=ON -DHDMI_AUDIO_RP2040=ON -DZERO_DBG_UART=ON -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build_zero_hdmiaudio --parallel 8
```
Затем в меню: **Options → Audio → HDMI** (драйвер 4; на RP2040 виден только с этим флагом),
ребут. UART покажет `hdmi_audio_hw_init: ...` и (при OOM) `HdmiAudioSubsys: init failed, free=N`.

### Что сделано
- **Гейт**: CMake-опция `HDMI_AUDIO_RP2040` (default OFF) → `HDMI_AUDIO_SUPPORTED` (hdmi.h).
  Дефолтные сборки не изменились (проверено: ZERO без флага и RP2350 MURM2 линкуются как раньше).
- **Перенос кодирования из ISR** (`HDMI_AUDIO_PREENCODE=1` на RP2040): producer (core0) зовёт
  `hdmi_produce_slot` → строит сырой пакет + `hdmi_pack_blob` сразу в очередь готовых 256-байт
  блобов; `hdmi_di_load` (ISR) только копирует 32×uint64. RP2350 путь (`PREENCODE=0`) — прежний
  (сырая очередь, кодирование на pop), байт-в-байт.
- **Память RP2040**: очередь 16×256=4КБ, sample-ring 256, `HDMI_AU_TARGET=8`, prod_cap=1.
  calloc ≈ 5 КБ. Включение кода стоит ~6 КБ статики (BSS блобов + RAM-функции).
- Включены тракты в `hdmi.c` (8 guard'ов → HDMI_AUDIO_SUPPORTED), `pwm_audio.cpp`,
  `Subsystem.{h,cpp}` (HdmiAudioSubsys вынесен из `#if !PICO_RP2040`), меню `OSDMain.cpp`.

### РИСКИ / на что смотреть на железе
1. **Память** — главный риск. Если `init failed, free=N` в UART → очередь/ring великоваты,
   уменьшить (или N покажет, сколько реально свободно — тогда наоборот можно поднять до 32).
2. **Stall tolerance ~1.3 мс** (очередь 16) — возможны дропы звука при доступе к SD. Если так —
   это ожидаемо для первого среза; обсудить двухстадийную схему (сырая 128-очередь + core1-pump).
3. **CPU**: probe сказал off-ISR влезает (~26.8 vs 31.7 µs). Но island-декорация теперь идёт на
   ВСЕХ строках на RP2040 — если видео рвётся/нет синхры, смотреть `[HDMI-PROBE]` (probe-сборка)
   и реальный isr.

## Следующий шаг

1. easty пересобирает Probe **v2** (с `-DHDMI_AUDIO_BUDGET_PROBE=ON`) и шлёт строку
   `[HDMI-PROBE] ... | inISR ... | offISR ...`. Ждём подтверждения: `offISR ... FITS`.
2. Если off-ISR FITS подтверждён → реализуем pre-encode ring (см. «ДИЗАЙН: off-ISR пэкер»):
   снять `#if !PICO_RP2040`, добавить кольцо (~2 КБ), перевести `hdmi_di_load` на поп-из-кольца.
3. Параллельно проверить остальные RP2040-блокеры: память аудио-буферов (~8.6 КБ vs ~5 КБ
   свободно), clk_div=1 без запаса.

## Probe v2 — что изменено (доп. к списку выше)

- `drivers/hdmi/hdmi.c`: `hdmi_probe_splat_ns` + `probe_splat_once` (256-байт копия),
  `hdmi_probe_budget_ns()` = 2×line_period, splat-бенч в `hdmi_probe_init`.
- `drivers/hdmi/hdmi.h`: externы `hdmi_probe_splat_ns`, `hdmi_probe_budget_ns`.
- `src/OSDMain.cpp` `drawDiagnostics`: оба вердикта (`+enc(ISR)` / `+splat(off)`) против 2× бюджета,
  расширенная UART-строка.
