package main
func f(x int){ switch x { case 0: println(x); fallthrough
case 1: println(1); default: return; } }