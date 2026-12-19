#pragma once

#include <coroutine>
#include <boost/cobalt/noop.hpp>
#include <boost/cobalt/task.hpp>
#include <boost/scope/scope_exit.hpp>

template<class T = void>
using UiTask = boost::cobalt::task<T>;

class UiFlow;
