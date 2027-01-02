#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfParallelHelperAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF18ParallelHelperPoolC1EONS_7CStringE(NKWebKit::WtfAbi::ParallelHelperPool* self, NKWebKit::WtfAbi::CString* threadName);
void APS5_VABI _ZN3WTF18ParallelHelperPoolC2EONS_7CStringE(NKWebKit::WtfAbi::ParallelHelperPool* self, NKWebKit::WtfAbi::CString* threadName);
void APS5_VABI _ZN3WTF18ParallelHelperPoolD1Ev(NKWebKit::WtfAbi::ParallelHelperPool* self);
void APS5_VABI _ZN3WTF18ParallelHelperPoolD2Ev(NKWebKit::WtfAbi::ParallelHelperPool* self);
void APS5_VABI _ZN3WTF18ParallelHelperPool13ensureThreadsEj(NKWebKit::WtfAbi::ParallelHelperPool* self, unsigned numThreads);
void APS5_VABI _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(NKWebKit::WtfAbi::ParallelHelperPool* self);
void APS5_VABI _ZN3WTF20ParallelHelperClientD1Ev(NKWebKit::WtfAbi::ParallelHelperClient* self);
void APS5_VABI _ZN3WTF20ParallelHelperClientD2Ev(NKWebKit::WtfAbi::ParallelHelperClient* self);
void APS5_VABI _ZN3WTF20ParallelHelperClient6finishEv(NKWebKit::WtfAbi::ParallelHelperClient* self);
void APS5_VABI _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(NKWebKit::WtfAbi::ParallelHelperClient* self);

}
