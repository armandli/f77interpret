C     FGETC, FPUTC, FSEEK, FTELL and FLUSH, among READ and WRITE
      PROGRAM UNITCH
      CHARACTER*8 C
      CHARACTER*1 D
      INTEGER FFPUTC, FFGETC, FFTELL
      INTEGER*8 K
      OPEN (10, FILE='one')
      WRITE (10, '(A)') 'first', 'second'
      PRINT *, FFTELL(10)
      CALL FPUTC(10, 'x')
      CALL FPUTC(10, 'yz', I)
      PRINT *, I, FFPUTC(10, CHAR(10)), FFTELL(10)
      WRITE (10, '(A)') 'third'
      CALL FTELL(10, K)
      PRINT *, K
C     what READ leaves of the file is for FGETC, and the other way round
      REWIND 10
      READ (10, '(A)') C
      PRINT *, C, FFTELL(10)
      DO 10 I = 1, 3
      CALL FGETC(10, D, J)
   10 PRINT *, D, J
      READ (10, '(A)') C
      PRINT *, C, FFTELL(10)
      C = '????????'
      PRINT *, FFGETC(10, C), C
C     from the start, the position and the end; without the FTELL gfortran
C     goes on with what READ has in its buffer
      CALL FSEEK(10, 2, 0)
      READ (10, '(A)') C
      PRINT *, C, FFTELL(10)
      CALL FSEEK(10, -3, 1, I)
      READ (10, '(A)') C
      PRINT *, C, I, FFTELL(10)
      CALL FSEEK(10, -6, 2, I)
      READ (10, '(A)') C
      PRINT *, C, I, FFTELL(10)
      PRINT *, FFGETC(10, C), '[', C, ']'
C     not possible: the unit stays where it is
      CALL FSEEK(10, 3, 0)
      CALL FSEEK(10, -1, 0, I)
      CALL FSEEK(10, 0, 3, J)
      PRINT *, I, J, FFTELL(10)
C     FPUTC changes a character, a WRITE after it ends the file
      CALL FPUTC(10, 'T')
      CALL FSEEK(10, 0, 0)
      READ (10, '(A)') C
      PRINT *, C
      READ (10, '(A)') C
      PRINT *, C
      CALL FLUSH(10)
      CALL FLUSH
      CLOSE (10, STATUS='DELETE')
C     no such unit
      PRINT *, FFTELL(33), FFGETC(33, C), FFPUTC(33, 'a'), FNUM(33)
      CALL FSEEK(33, 0, 0, I)
      PRINT *, I
C     the bytes of an unformatted file
      OPEN (11, FILE='two', FORM='UNFORMATTED')
      WRITE (11) 'abc'
      WRITE (11) 'defg'
      PRINT *, FFTELL(11)
      REWIND 11
      CALL FGETC(11, D)
      PRINT *, ICHAR(D), FFTELL(11)
      CALL FSEEK(11, 11, 0)
      READ (11) C(1:4)
      PRINT *, C(1:4)
      CLOSE (11, STATUS='DELETE')
      CALL FPUT('a')
      CALL FPUTC(6, 'b', I)
      CALL FPUT(CHAR(10))
      PRINT *, I
      END
C     the functions: a name is one or the other in a unit
      INTEGER FUNCTION FFPUTC(N, C)
      CHARACTER*(*) C
      FFPUTC = FPUTC(N, C)
      END
      INTEGER FUNCTION FFGETC(N, C)
      CHARACTER*(*) C
      FFGETC = FGETC(N, C)
      END
      INTEGER FUNCTION FFTELL(N)
      FFTELL = FTELL(N)
      END
