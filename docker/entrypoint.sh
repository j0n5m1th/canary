#!/usr/bin/env bash
# Container entrypoint. Starts as root, hands each directory in CANARY_VOLUME_DIRS (set by docker-compose.yml,
# space separated) to the dev user (Docker creates a named volume's mount point root-owned), then drops to that
# user for the command, so nothing running in the container has root or sudo.
# If the container was started as another user (`docker run --user`), it just runs the command.
set -e
if [ "$(id -u)" != "0" ]; then
  exec "$@"
fi

user=dev
uid=$(id -u "$user")
gid=$(id -g "$user")
for dir in ${CANARY_VOLUME_DIRS:-}; do
  if [ -d "$dir" ] && [ "$(stat -c %u "$dir")" != "$uid" ]; then
    chown "$uid:$gid" "$dir"
  fi
done

export HOME="/home/$user" USER="$user" LOGNAME="$user"
exec setpriv --reuid="$uid" --regid="$gid" --init-groups "$@"
