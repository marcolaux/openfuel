# Sourced by the console scripts: takes VITA_HOST and VITA_LOG_PORT from tools/local.env or ~/.config/openfuel.env
# when the environment has none (tools/local.env.example). Lines NAME=value, nothing else is run.
for _f in "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/local.env" "$HOME/.config/openfuel.env" "$HOME/.config/fuel-vita.env"; do # the last: its name before 2026-12-29
	[ -f "$_f" ] || continue
	while IFS='=' read -r _name _value; do
		case "$_name" in
		VITA_HOST) [ -n "${VITA_HOST:-}" ] || export VITA_HOST="$_value" ;;
		VITA_LOG_PORT) [ -n "${VITA_LOG_PORT:-}" ] || export VITA_LOG_PORT="$_value" ;;
		esac
	done <"$_f"
done
unset _f _name _value
