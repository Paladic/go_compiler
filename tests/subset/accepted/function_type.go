package main

var operation func(int, int) int
var callback func(string)
var log func(string, ...int)
func create() func(int) int { return func(x int) int {return x*2} }
