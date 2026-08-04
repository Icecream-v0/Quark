#!/bin/sh
cd /home/user/hch || exit 1
python3 mock_api.py 8399 >/dev/null 2>&1 & MPID=$!
trap 'kill $MPID 2>/dev/null' EXIT
sleep 0.6
mkdir -p /tmp/hchdemo && cd /tmp/hchdemo && rm -rf * .hch 2>/dev/null
export ANTHROPIC_BASE_URL=http://127.0.0.1:8399 ANTHROPIC_API_KEY=demo
HCH=/home/user/hch/hch
echo "########## A: you type plain English; it writes the file. 'quit' just quits. ##########"
printf 'writefile my solution for two-sum\nquit\n' | $HCH -y 2>&1
echo "---- what is now on your disk:"; cat solution.txt; echo
echo "########## B: /status — your whole setup on one screen ##########"
printf '/status\n/quit\n' | $HCH 2>&1
echo "########## C: /tokens — where your context budget goes ##########"
printf '/tokens\n/quit\n' | $HCH 2>&1
echo "########## D: it keeps a live task list for you ##########"
printf 'playtodo the demo\n/todos\n/quit\n' | $HCH -y 2>&1
