# Verify that the child has a terminal on all three standard streams.
[[ -t 0 && -t 1 && -t 2 ]] || exit 1
exit 23
