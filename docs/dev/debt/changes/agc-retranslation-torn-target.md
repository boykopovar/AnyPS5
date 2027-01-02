# libSceAgcDriver

## add Functional

- [Pipeline input retranslation](../../../core/libs/prx/libSceAgcDriver/tools/PipelineRetranslate.cpp) (libSceAgcDriver) - Retranslation cuts a torn tail of the target input store without recording an input loss, because the tail an interrupted retranslation append leaves is rewritten by the retry. A tail torn by a title that has not reopened the store since is cut with no loss record. Closes when: the store tells which writer left its torn tail.
