package main

func f() { defer file.Close(); go worker.Run() }
