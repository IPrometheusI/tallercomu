#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

print_header() {
  echo "========================================"
  echo " Instalador interactivo de dependencias"
  echo "========================================"
}

confirm() {
  local prompt="$1"
  local reply
  read -r -p "${prompt} [y/N]: " reply
  case "${reply}" in
    y|Y|yes|YES) return 0 ;;
    *) return 1 ;;
  esac
}

require_cmd() {
  local cmd="$1"
  if ! command -v "${cmd}" >/dev/null 2>&1; then
    return 1
  fi
  return 0
}

install_linux_apt() {
  echo "Detectado: Debian/Ubuntu (APT)"
  echo "Se instalarán: build-essential, make, pkg-config, libmariadb-dev, nano, bash"
  if confirm "¿Continuar con apt-get?"; then
    sudo apt-get update
    sudo apt-get install -y build-essential make pkg-config libmariadb-dev nano bash
  else
    echo "Instalación cancelada."
    return 1
  fi

  if ! require_cmd mysql_config; then
    echo "No se encontró mysql_config. Puede faltar libmysqlclient-dev."
    if confirm "¿Instalar default-libmysqlclient-dev?"; then
      sudo apt-get install -y default-libmysqlclient-dev
    fi
  fi
}

install_macos_brew() {
  echo "Detectado: macOS (Homebrew)"
  if ! require_cmd brew; then
    echo "Homebrew no está instalado. Instálalo desde https://brew.sh/"
    return 1
  fi

  echo "Se instalarán: mariadb-connector-c, nano, bash, make (si falta)"
  if confirm "¿Continuar con brew?"; then
    brew install mariadb-connector-c
    brew install nano
    brew install bash
    if ! require_cmd make; then
      brew install make
    fi
  else
    echo "Instalación cancelada."
    return 1
  fi

  if ! require_cmd mysql_config; then
    echo "mysql_config no está en PATH."
    echo "Sugerencia:"
    echo "  export PATH=\"/opt/homebrew/opt/mariadb-connector-c/bin:\$PATH\""
    echo "  export CPPFLAGS=\"-I/opt/homebrew/opt/mariadb-connector-c/include\""
    echo "  export LDFLAGS=\"-L/opt/homebrew/opt/mariadb-connector-c/lib\""
  fi
}

install_windows() {
  echo "Detectado: Windows (Git Bash/MSYS/MINGW/Cygwin)"
  echo "Se intentará usar Chocolatey o winget si están disponibles."

  if require_cmd choco; then
    echo "Se instalarán: mingw, make, mariadb-connector-c, nano"
    if confirm "¿Continuar con Chocolatey?"; then
      choco install -y mingw make mariadb-connector-c nano
      return 0
    fi
  fi

  if require_cmd winget; then
    echo "Se instalarán: MinGW, MariaDB Connector/C y nano (si existen en winget)."
    if confirm "¿Continuar con winget?"; then
      winget install -e --id MSYS2.MSYS2 || true
      winget install -e --id MariaDB.MariaDB || true
      winget install -e --id GNU.nano || true
      return 0
    fi
  fi

  echo "No se detectó un gestor de paquetes compatible."
  echo "Opciones recomendadas:"
  echo "  - Instalar MSYS2 y usar pacman para gcc/make."
  echo "  - Instalar MariaDB Connector/C manualmente."
  return 1
}

install_termux() {
  echo "Detectado: Android (Termux)"
  echo "Se instalarán: clang, make, pkg-config, mariadb-connector-c, nano, bash"
  if confirm "¿Continuar con pkg?"; then
    pkg update -y
    pkg install -y clang make pkg-config mariadb-connector-c nano bash
  else
    echo "Instalación cancelada."
    return 1
  fi
}

install_alpine() {
  echo "Detectado: Alpine (apk)"
  echo "Se instalarán: build-base, pkgconf, mariadb-connector-c-dev, nano, bash"
  local apk_cmd="apk"
  if require_cmd sudo; then
    apk_cmd="sudo apk"
  fi
  if confirm "¿Continuar con apk?"; then
    ${apk_cmd} add --no-cache build-base pkgconf mariadb-connector-c-dev nano bash
  else
    echo "Instalación cancelada."
    return 1
  fi
}

main() {
  print_header
  echo "Directorio del proyecto: ${ROOT_DIR}"

  local uname_s
  uname_s="$(uname -s 2>/dev/null || true)"

  if require_cmd pkg && [[ -d "/data/data/com.termux/files/usr" ]]; then
    install_termux
    echo "Dependencias instaladas (o verificadas)."
    echo "Puedes compilar desde ${ROOT_DIR}/source con: make"
    return 0
  fi

  if [[ "${uname_s}" == "Linux" ]]; then
    if require_cmd apk; then
      install_alpine
    elif require_cmd apt-get; then
      install_linux_apt
    else
      echo "No se detectó un gestor soportado (apk o apt-get)."
      return 1
    fi
  elif [[ "${uname_s}" == "Darwin" ]]; then
    install_macos_brew
  elif [[ "${uname_s}" == MINGW* || "${uname_s}" == MSYS* || "${uname_s}" == CYGWIN* ]]; then
    install_windows
  else
    echo "Sistema operativo no reconocido: ${uname_s}"
    return 1
  fi

  echo "Dependencias instaladas (o verificadas)."
  echo "Puedes compilar desde ${ROOT_DIR}/source con: make"
}

main "$@"
