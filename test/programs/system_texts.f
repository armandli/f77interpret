C     The program's arguments (there are none), the environment and other
C     texts, with keywords
      PROGRAM TEXTS
      CHARACTER*40 C, D
      CHARACTER*2 T
      INTEGER FHOSTN
      PRINT *, IARGC(), COMMAND_ARGUMENT_COUNT()
      CALL GETARG(1, C)
      PRINT *, '[', C, ']'
      CALL GET_COMMAND_ARGUMENT(0, LENGTH=L, STATUS=I)
      CALL GET_COMMAND(LENGTH=K, STATUS=J)
      PRINT *, L .GT. 0, I, K .EQ. L, J
      T = 'xx'
      CALL GET_COMMAND_ARGUMENT(NUMBER=1, STATUS=I, VALUE=T, LENGTH=L)
      PRINT *, '[', T, ']', I, L
      CALL GET_COMMAND_ARGUMENT(-1, T, L, I)
      PRINT *, I
      CALL GETENV('PATH', C)
      CALL GET_ENVIRONMENT_VARIABLE('PATH', D, L, I)
      PRINT *, C .EQ. D, L .GT. 0
      CALL GET_ENVIRONMENT_VARIABLE('PATH', T, STATUS=I)
      PRINT *, T .EQ. C(1:2), I
      CALL GET_ENVIRONMENT_VARIABLE('NO SUCH NAME', C, L, I)
      PRINT *, '[', C, ']', L, I
      CALL GET_ENVIRONMENT_VARIABLE('PATH ', STATUS=I,
     &                              TRIM_NAME=.FALSE.)
      PRINT *, I
      CALL GETLOG(C)
      PRINT *, C .NE. ' '
      CALL HOSTNM(C, I)
      PRINT *, I, FHOSTN(D), C .EQ. D
      CALL TTYNAM(33, C)
      PRINT *, '[', C, ']'
      OPEN (10, FILE='x')
      L = ISATTY(10)
      PRINT *, L, FNUM(10) .GT. 2
      CLOSE (10, STATUS='DELETE')
      END
C     the functions: a name is one or the other in a unit
      INTEGER FUNCTION FHOSTN(A)
      CHARACTER*(*) A
      FHOSTN = HOSTNM(A)
      END
