# libSceNKWebKit

## add Unknown function info

- [SQLiteFileSystem database files](../../../core/libs/prx/libSceNKWebKit/src/SQLiteFileSystemDatabase.cpp) - not compared with a console module. `deleteDatabaseFile` follows [SQLiteFileSystem.cpp:83–92](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/sql/SQLiteFileSystem.cpp#L83-L92): it deletes the file and its `-wal` and `-shm` companions and returns true only when none of the three exists afterwards; a directory of that name stays and gives false, and an empty or null path is not special-cased. `databaseCreationTime` follows the POSIX branch of [FileSystemPOSIX.cpp:183–209](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/posix/FileSystemPOSIX.cpp#L183-L209) (guest `stat` birth time in whole seconds, none without a file). Programs built below 6.00 get the result through a hidden pointer, later ones in RAX and DL, as Sony's source compiles.

## remove `_ZN7WebCore16SQLiteFileSystem18deleteDatabaseFileERKN3WTF6StringE`
