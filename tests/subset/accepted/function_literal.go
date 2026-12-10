package main

func f(){ a,b := func(x int) (int, int) { return x, x*x }(5); println(a,b) }
