.PHONY: test test-c test-python clean

test: test-c test-python

test-c:
	$(MAKE) -C components/runtime/service-core/tests test
	$(MAKE) -C components/user/libuser/tests test

test-python:
	PYTHONPATH=harness python3 -m unittest discover -s harness/tests -p 'test_*.py'

clean:
	$(MAKE) -C components/runtime/service-core/tests clean
	$(MAKE) -C components/user/libuser/tests clean
