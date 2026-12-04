# Публикация на GitHub

Репозиторий подготовлен как один набор каталогов (`kernel/`, `device/`, `extras/`, `docs/`). При желании разделите его на два-три репозитория: `kernel/` и `device/` не зависят друг от друга.

## Первый push

```
cd repo-r22
git init -b main
git add .
git status --short          # см. docs/PRIVACY.md
git commit -m "Initial import: BALMUDA X01A Nura/Linux port"
git remote add origin git@github.com:<USER>/<REPO>.git
git push -u origin main
```

Если git на машине недоступен, проще всего загрузить ZIP через веб-интерфейс GitHub (`Add file → Upload files`), предварительно проверив `.gitignore`.

## Рекомендованное имя

`nura-balmuda-x01a` (неофициальный порт R22). В описании репозитория укажите: «Unofficial Nura (postmarketOS) and Linux port for BALMUDA X01A / A101BM. Experimental».

## Issue template

Стандартный шаблон лежит в `.github/ISSUE_TEMPLATE/bug_report.md`. Просите пользователей не прикладывать скриншоты с личными данными и не указывать свои сети/номера.
