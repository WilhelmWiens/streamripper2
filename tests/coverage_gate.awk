BEGIN { FS = ":" }
/^LF:/ { lines += $2 }
/^LH:/ { lines_hit += $2 }
/^BRF:/ { branches += $2 }
/^BRH:/ { branches_hit += $2 }
END {
    if (!lines || lines_hit * 100 < lines * 95) {
	printf "Line coverage must be at least 95%% (got %d/%d)\n", lines_hit, lines > "/dev/stderr"
	failed = 1
    }
    if (!branches || branches_hit * 100 <= branches * 80) {
	printf "Branch coverage must be above 80%% (got %d/%d)\n", branches_hit, branches > "/dev/stderr"
	failed = 1
    }
    exit failed
}
