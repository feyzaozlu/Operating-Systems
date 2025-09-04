CXX = g++
CXXFLAGS = -g -std=c++11

all: testrun

testrun: testrun.o hw2.o
	$(CXX) $(CXXFLAGS) -o testrun testrun.o hw2.o -lpthread

testrun.o: testrun.cpp hw2.h
	$(CXX) $(CXXFLAGS) -c testrun.cpp

hw2.o: hw2.cpp hw2.h monitor.h
	$(CXX) $(CXXFLAGS) -c hw2.cpp

clean:
	rm -f testrun.o hw2.o testrun

