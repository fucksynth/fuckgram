# fuckgram

<img src="Telegram/Resources/art/icon256.png" width="96" align="right" alt="Иконка fuckgram">

[ [English](README.md) | Русский ]

fuckgram — клиент Telegram для компьютера с плагинами на Lua. В основе
[Telegram Desktop](https://github.com/telegramdesktop/tdesktop) 7.4.6, и в
него входит всё, что есть в [AyuGram Desktop](https://github.com/AyuGram/AyuGramDesktop).

[![Windows](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml/badge.svg?branch=release)](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml)
[![Release](https://img.shields.io/github/v/release/fucksynth/fuckgram?label=release)](https://github.com/fucksynth/fuckgram/releases/latest)

Новости: [@fuckgramdesktop](https://t.me/fuckgramdesktop) ·
Плагины: [@fuckgramplugins](https://t.me/fuckgramplugins) ·
[Официальные плагины](https://github.com/fucksynth/fuckgram-plugins)

> Пока мы собираем только под Windows 10 и новее, x64 (Qt 6). Последний
> релиз — [7.4.6.1](https://github.com/fucksynth/fuckgram/releases/latest),
> дальше клиент обновляется сам. Сборок для Linux и macOS пока нет.

## Как установить

Скачайте zip `win-x64` со страницы
[Releases](https://github.com/fucksynth/fuckgram/releases/latest) и положите
`fuckgram.exe` в отдельную папку: свои данные клиент хранит рядом с exe.

Больше ничего вручную качать не придётся. Раз в сутки клиент проверяет,
не вышел ли новый стабильный релиз, скачивает его в фоне и ставит, только
если архив совпадает по SHA-256 и подписан нашим ключом Ed25519. Когда
обновление готово, под списком чатов появится «Обновить fuckgram», а после
перезапуска клиент покажет, что изменилось. Состояние, кнопка проверки и
переключатель обновлений — в настройках fuckgram → Обновления.
Пре-релизы не предлагаются.

## Что внутри

Всё из AyuGram Desktop: режим призрака, история сообщений и защита от
удаления, режим стримера, переводчик, шрифты и оформление, локальные
функции Telegram Premium. А сверху мы добавили плагины.

### Плагины на Lua 5.4

Плагин может встроиться в клиент в 45 местах: новые и отправляемые
сообщения; меню сообщений, чатов, профилей, кнопки отправки и главное
меню; любой раздел настроек; текст в чатах и в списке чатов; ссылки,
ответы, реакции, звонки, плеер, строки профиля, экраны; и сырые запросы,
ответы и обновления MTProto.

Что умеет плагин:

- **Интерфейс.** Своя страница настроек (переключатели, выбор, поля ввода,
  ползунки, вложенные страницы), пункты меню с иконками где угодно, окна и
  всплывающие уведомления, своя отрисовка: холст для строк и плавающие
  панели поверх окна.
- **API.** Отправлять, править и удалять сообщения (Markdown и HTML);
  работать с чатами, пользователями, полем ввода и музыкальным плеером;
  хранить свои настройки и файлы; таймеры, JSON, HTTPS к заявленным
  адресам, корутины; любой метод API через `tg.invoke` с кодеком TL слоя
  клиента.
- **Переводы.** `locales/<язык>.json` и `plugin.t()` с формами
  множественного числа, плюс переведённые имя и описание в манифесте, так
  что плагин говорит на языке интерфейса.

Плагин — это чужой код внутри вашего Telegram, поэтому рамки у него
жёсткие:

- Каждый плагин работает в своём состоянии Lua. Никаких процессов, `load`,
  `debug` и байткода, а из файлов доступна только своя папка данных.
- На каждый вызов есть лимит времени: 50 мс для фильтра отправки, 200 мс
  для событий, 1 с для пунктов меню. Памяти — не больше 64 МБ. Плагин,
  который упал 5 раз, останавливается.
- Права перечислены в манифесте, а код проверяется при импорте. Если
  плагин использует больше или меньше, чем заявил, он не установится.
- Платежи, звёзды, подарки, входы, сеансы, пароль, Telegram Passport и
  удаление аккаунта по запросу плагина всегда ждут, пока вы нажмёте
  «Разрешить».
- Если клиент упал во время запуска плагинов, включается безопасный режим.

Плагинами управляют в разделе Настройки → Плагины. У каждого своя карточка
с иконкой, версией и правами: его можно включить или выключить, открыть
настройки и журнал, отправить кому-нибудь или удалить. Для авторов есть
режим разработчика: папки плагинов перезагружаются при сохранении.

В каталоге плагинов — проверенный канал и официальный репозиторий, а также
каналы, которые вы добавите сами, с категориями, поиском и обновлениями.
А можно просто открыть файл `.flua` в любом чате.

### Ещё

- 12 иконок приложения на выбор (настройки fuckgram → Оформление → Иконка приложения).

## Плагины

Наши плагины лежат в
[fucksynth/fuckgram-plugins](https://github.com/fucksynth/fuckgram-plugins)
и в канале [@fuckgramplugins](https://t.me/fuckgramplugins), их же
показывает каталог в клиенте. Вот некоторые:

| Плагин | Что делает |
|---|---|
| Плеер Material | музыкальный плеер карточкой Material 3 поверх окна |
| Пиксельный котик | по окну гуляет пиксельный котик 8 пород, его можно погладить и перенести мышью |
| Чистые ссылки | убирает метки (`utm_*`, `fbclid`, `si`…) из отправляемых ссылок |
| Калькулятор | `2+2*2=` уходит как `2+2*2 = 6` |
| Курсы валют | `/cur 100 usd rub` отправляет сумму по сегодняшнему курсу |
| Раскладка | исправляет текст, набранный не в той раскладке |
| Автоответчик | отвечает в личных чатах, пока вас нет |
| Витрина API | все виды страниц, меню и отрисовки, доступные плагину |

Если хотите написать свой, начните с примеров (hello, weather, raw,
selftest) в [examples/plugins](examples/plugins).

## Как написать плагин

Плагин — это папка с `manifest.json`, `init.lua` и, если нужны переводы,
`locales/`:

```lua
plugin.on("message.send", function(draft)
    if draft.text == "/shrug" then
        return "¯\\_(ツ)_/¯"
    end
end)

plugin.menu{
    place = "main",
    text = plugin.t("menu.hello"),
    icon = "plugins",
    on_click = function() tg.toast(plugin.t("hello")) end,
}
```

Упаковать его можно командой `python tools/flua_pack.py <папка>`. Про API,
права, страницы, переводы и каталог написано в
[docs/plugins.md](docs/plugins.md), а типы для редакторов лежат в
[docs/sdk/fuckgram.lua](docs/sdk/fuckgram.lua).

## Сборка

- [Windows](docs/building-win.md)
- [Linux](docs/building-linux.md)
- [macOS](docs/building-mac.md)
- [Как мы выпускаем релиз](docs/releasing.md)

Понадобятся свои [ключи API](docs/api_credentials.md). Основная ветка —
`release`, из неё собирается Release-клиент. Текущая работа идёт в `dev`,
оттуда собирается Debug.

## Безопасность

Если нашли уязвимость, сообщите о ней закрыто, как описано в
[SECURITY.md](SECURITY.md). Там же рассказано, как подписываются
обновления и каталог плагинов.

## Лицензия

GPL-3.0, см. [LICENSE](LICENSE). fuckgram — форк, и исходные уведомления об
авторских правах Telegram Desktop и AyuGram Desktop остаются в их файлах.

## Спасибо

- [AyuGram Desktop](https://github.com/AyuGram/AyuGramDesktop) от Radolyn Labs,
  на котором построен этот клиент
- [Telegram Desktop](https://github.com/telegramdesktop/tdesktop)
- [exteraGram](https://github.com/exteraSquad/exteraGram) и
  [exDesktop](https://github.com/metawka/exDesktop): их точки встраивания
  плагинов и каталог подсказали нам путь
- Клиенты, которых благодарит AyuGram: [Kotatogram](https://github.com/kotatogram/kotatogram-desktop),
  [64Gram](https://github.com/TDesktop-x64/tdesktop),
  [Forkgram](https://github.com/forkgram/tdesktop)
- Библиотеки: [Lua](https://www.lua.org), [JSON for Modern C++](https://github.com/nlohmann/json),
  [SQLite](https://github.com/sqlite/sqlite), [sqlite_orm](https://github.com/fnc12/sqlite_orm)
