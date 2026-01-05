#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "${SCRIPT_DIR}/.." && pwd)

ENV_EXAMPLE="${ROOT_DIR}/.env.example"
ENV_FILE="${ROOT_DIR}/.env"

confirm() {
  printf "%s [y/N]: " "$1" >&2
  read -r reply
  case "$reply" in
    y|Y|yes|YES) return 0 ;;
    *) return 1 ;;
  esac
}

prompt_default() {
  prompt_val="$1"
  def_val="$2"
  input_val=""
  printf "%s [%s]: " "$prompt_val" "$def_val" >&2
  read -r input_val
  if [ -z "$input_val" ]; then
    printf "%s" "$def_val"
  else
    printf "%s" "$input_val"
  fi
}

update_env() {
  key_val="$1"
  value_val="$2"
  if grep -q "^${key_val}=" "$ENV_FILE"; then
    awk -v k="$key_val" -v v="$value_val" 'BEGIN{FS=OFS="="} $1==k{$0=k"="v} {print}' \
      "$ENV_FILE" > "${ENV_FILE}.tmp"
    mv "${ENV_FILE}.tmp" "$ENV_FILE"
  else
    printf "%s=%s\n" "$key_val" "$value_val" >> "$ENV_FILE"
  fi
}

if [ ! -f "$ENV_EXAMPLE" ]; then
  echo "No se encontro .env.example en ${ROOT_DIR}"
  exit 1
fi

if [ -f "$ENV_FILE" ]; then
  if ! confirm "Existe .env. Deseas sobrescribirlo"; then
    echo "Operacion cancelada."
    exit 1
  fi
fi

cp "$ENV_EXAMPLE" "$ENV_FILE"

echo "Selecciona modo:"
echo "  1) server"
echo "  2) cliente"
printf "Opcion: "
read -r mode

case "$mode" in
  1|server|SERVER|servidor|SERVIDOR)
    db_host=$(prompt_default "DB_HOST" "localhost")
    db_user=$(prompt_default "DB_USER" "tu_usuario_db")
    db_pass=$(prompt_default "DB_PASS" "tu_contrasena_db")
    db_name=$(prompt_default "DB_NAME" "chatdb")
    db_port=$(prompt_default "DB_PORT" "3306")

    update_env "DB_HOST" "$db_host"
    update_env "DB_USER" "$db_user"
    update_env "DB_PASS" "$db_pass"
    update_env "DB_NAME" "$db_name"
    update_env "DB_PORT" "$db_port"

    set -a
    . "$ENV_FILE"
    set +a

    cd "${ROOT_DIR}/source"
    ./server
    ;;
  2|client|CLIENT|cliente|CLIENTE)
    server_ip=$(prompt_default "SERVER_IP" "localhost")
    server_port=$(prompt_default "SERVER_PORT" "8080")

    update_env "SERVER_IP" "$server_ip"
    update_env "SERVER_PORT" "$server_port"

    set -a
    . "$ENV_FILE"
    set +a

    cd "${ROOT_DIR}/source"
    ./cliente
    ;;
  *)
    echo "Opcion invalida."
    exit 1
    ;;
esac
