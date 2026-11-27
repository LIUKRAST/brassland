#!/bin/bash
trap 'pkill -P $$' EXIT
i=$1
limit=45      # silent frames before hiding the bars (~1.5s at 30fps)
zeros=0
hidden=0

cava -p ~/.config/cava/waybar_config | while IFS=';' read -r -a v; do
    sum=0
    for x in "${v[@]}"; do sum=$((sum + x)); done

    if (( sum == 0 )); then
        zeros=$((zeros + 1))
    else
        zeros=0
    fi

    if (( zeros >= limit )); then
        if (( hidden == 0 )); then
            echo '{"text":""}'
            hidden=1
        fi
    else
        hidden=0
        printf '{"text":".","class":["cb","h%s"]}\n' "${v[i-1]}"
    fi
done