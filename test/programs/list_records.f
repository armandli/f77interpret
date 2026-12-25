C     list-directed READ from files: records, and where the next READ goes on
      PROGRAM RECS
      CHARACTER*6 C, B
      CHARACTER*60 T
      CHARACTER CR
      INTEGER N(4)
      LOGICAL P
      OPEN (10, STATUS='SCRATCH')
      WRITE (10, 5) '1 2 3 rest', '4', ' ', '5, 6', ',7', '8,', ',9',
     &  '10 11 / 12', '13', '''one', ' two''', '14 (1', '15', '16'
    5 FORMAT (A)
      REWIND 10
C     what is left of a record is skipped
      READ (10, *) I, J
      PRINT *, I, J
C     records are read until all items have values
      READ (10, *) N
      PRINT *, N
      READ (10, *) I, J, K
      PRINT *, I, J, K
      READ (10, *) N
      PRINT *, N
      READ (10, *) I
      PRINT *, I
      READ (10, *) T
      PRINT *, T
C     over one record back
      BACKSPACE 10
      BACKSPACE 10
      READ (10, *) C
      PRINT *, C
C     values before an error stay, and the record is over
      READ (10, *, IOSTAT=IS) I, J, K
      PRINT *, IS, I, J, K
      READ (10, *) I
      PRINT *, I
C     the end within the items, and after it
      READ (10, *, IOSTAT=IS) I, J
      PRINT *, IS, I, J
      READ (10, *, IOSTAT=IS) I
      PRINT *, IS
      BACKSPACE 10
      BACKSPACE 10
      READ (10, *, END=20, ERR=20) I
      PRINT *, I
      READ (10, *, END=30, ERR=20) I
   20 PRINT *, 'not here'
   30 CONTINUE
C     no items: one record is skipped
      REWIND 10
      READ (10, *)
      READ (10, *) I
      READ (10, *)
      READ (10, *) J
      PRINT *, I, J
C     with a format in turn, also within a record
      REWIND 10
      READ (10, '(I1, $)') I
      READ (10, *) J
      READ (10, '(I1)') K
      PRINT *, I, J, K
C     too large a value leaves the unit after the character behind it
      REWIND 10
      WRITE (10, 5) '99999999999 77 5', '2*1 34', '''a''b 6', '8'
      REWIND 10
      READ (10, *, IOSTAT=IS) I
      READ (10, *) J, K
      PRINT *, IS, J, K
      READ (10, *, IOSTAT=IS) I, X
      READ (10, '(I2)') J
      PRINT *, IS, I, J
      READ (10, *, IOSTAT=IS) C
      READ (10, *) J
      PRINT *, IS, J
C     carriage returns separate values and are no part of a text
      CR = CHAR(13)
      REWIND 10
      WRITE (10, 5) '1'//CR, CR, '2'//CR//'3', '''a'//CR, 'b'''//CR,
     &  'T'//CR, 'c'//CR//'d'
      REWIND 10
      READ (10, *) I, J, K
      READ (10, *) C
      READ (10, *) P
      READ (10, *) B
      PRINT *, I, J, K, C, P, B
C     the last record needs no newline, and a text no end
      REWIND 10
      WRITE (10, 5) '1'
      WRITE (10, '(A, $)') '2 ''end'
      REWIND 10
      READ (10, *) I, J, C
      READ (10, *, IOSTAT=IS) K
      PRINT *, I, J, C, IS
C     units and records that do not take it
      WRITE (12, '(A, $)') 'open'
      READ (12, *, IOSTAT=IS) I
      PRINT *, IS
      CLOSE (12, STATUS='DELETE')
      OPEN (12, STATUS='SCRATCH', FORM='UNFORMATTED')
      READ (12, *, IOSTAT=IS) I
      PRINT *, IS
      OPEN (13, STATUS='SCRATCH', ACCESS='DIRECT', RECL=9,
     &  FORM='FORMATTED')
      READ (13, *, IOSTAT=IS) I
      PRINT *, IS
C     RECL= cuts no line
      OPEN (14, FILE='lines')
      WRITE (14, 5) '1 2 3', '4 5 6'
      CLOSE (14)
      OPEN (14, FILE='lines', RECL=3)
      READ (14, *) I, J, K
      READ (14, '(I1)') N(1)
      PRINT *, I, J, K, N(1)
      CLOSE (14, STATUS='DELETE')
      END
