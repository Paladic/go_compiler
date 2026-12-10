package main

func log(prefix string, values ...int) {}
func use(xs []int) { log("values", xs...) }
