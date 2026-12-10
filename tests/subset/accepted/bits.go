package main
func bits(x,y int) int {p := &x; x = *p & y | x ^ y &^ 1; x <<= 2; x >>= 1; x &= y; x |= y; x ^= y; x &^= y; x %= 3; return ^x}
